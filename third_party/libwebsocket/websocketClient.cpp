#include "websocketClient.h"
#include "business/LUMIErrorCode.h"
#include <cstddef>
#include <cstdio>
#include <future>
#include <string.h>
#include <string>
#include <regex>
#include <algorithm>
#include <atomic>
#include <thread>
#include <chrono>

#ifdef __ANDROID__
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <unistd.h>
#include <fcntl.h>
#elif defined(_WIN32) || defined(_WIN64)
// Windows系统下，这些函数在ws2_32.lib中提供
// 不需要显式包含头文件，因为libwebsockets已经处理了
#else
#include <arpa/inet.h>
#include <netdb.h>
#endif

#include <spdlog/spdlog.h>

#define WSC_VERSION "3.0.7"

using namespace std;

// 全局重试策略
static const lws_retry_bo_t retry = {
    nullptr, // retry_ms_table
    0,       // retry_ms_table_count
    0,       // conceal_count
    3,       // secs_since_valid_ping
    10,      // secs_since_valid_hangup
    0        // jitter_percent
};

// HTTP回调函数
int httpCallback(struct lws *wsi,
                 enum lws_callback_reasons reason,
                 void *user,
                 void *in,
                 size_t len)
{
    CWSClient *wsclient = nullptr;
    const struct lws_protocols *protocols = lws_get_protocol(wsi);
    if (protocols && protocols[0].user)
    {
        wsclient = static_cast<CWSClient *>(protocols[0].user);
    }

    if (!wsclient)
    {
        spdlog::warn("httpCallback: wsclient is null\n");
        return WEBSOCKETERR_CALLBACK_CONTEXT_NULL;
    }

    switch (reason)
    {
    case LWS_CALLBACK_PROTOCOL_INIT:
        break;

    case LWS_CALLBACK_ESTABLISHED_CLIENT_HTTP:
    {
        char buf[128];
        lws_get_peer_simple(wsi, buf, sizeof(buf));
        int httpResponse = static_cast<int>(lws_http_client_http_response(wsi));

        // WebSocket 连接成功时返回 101 Switching Protocols
        // HTTP 连接成功时返回 200 OK
        if (httpResponse == 200 || httpResponse == 101)
        {
            wsclient->setError(0);
            spdlog::debug("HTTP/WebSocket connection established, response: {}", httpResponse);
        }
        else
        {
            wsclient->setError(WEBSOCKETERR_LOCAL_NET_CONNECT_FAILED, "HTTP response: " + std::to_string(httpResponse));
        }

        spdlog::debug("httpResponse {}", httpResponse);
        break;
    }

    case LWS_CALLBACK_CLOSED_CLIENT_HTTP:
    {
        wsclient->isBreak = true;
        lws_cancel_service(lws_get_context(wsi));
        spdlog::debug("http connect closed\n");
        break;
    }

    case LWS_CALLBACK_CLIENT_APPEND_HANDSHAKE_HEADER:
    {
        unsigned char **pl = static_cast<unsigned char **>(in);
        unsigned char *end = (*pl) + len;
        std::string content_length = "0";

        // 设置POST请求的头部
        if (wsclient->isPost)
        {
            auto content_length_it = wsclient->m_headers.find("Content-Length:");
            if (content_length_it != wsclient->m_headers.end())
            {
                int ret = lws_add_http_header_by_token(wsi, WSI_TOKEN_HTTP_CONTENT_LENGTH,
                                                   reinterpret_cast<unsigned char *>(const_cast<char *>(content_length_it->second.c_str())),
                                                   static_cast<int>(content_length_it->second.length()), pl, end);
                if (ret != 0)
                {
                    wsclient->setError(WEBSOCKETERR_LOCAL_NET_HTTP_ADD_HEADER_ERROR, "Failed to add Content-Length header");
                    spdlog::error("http add header WSI_TOKEN_HTTP_CONTENT_LENGTH error:%s\n", content_length_it->second.c_str());
                    return WEBSOCKETERR_LOCAL_NET_HTTP_ADD_HEADER_ERROR;
                }
                content_length = content_length_it->second;
                wsclient->m_headers.erase(content_length_it);
            }
        }

        // 设置其他自定义头部
        for (const auto &header : wsclient->m_headers)
        {
            int ret = lws_add_http_header_by_name(wsi,
                                                  reinterpret_cast<unsigned char *>(const_cast<char *>(header.first.c_str())),
                                                  reinterpret_cast<unsigned char *>(const_cast<char *>(header.second.c_str())),
                                                  static_cast<int>(header.second.length()), pl, end);
            if (ret != 0)
            {
                wsclient->setError(WEBSOCKETERR_LOCAL_NET_HTTP_ADD_HEADER_ERROR, "Failed to add header: " + header.first);
                spdlog::error("http add header %s error:%s\n", header.first.c_str(), header.second.c_str());
                return WEBSOCKETERR_LOCAL_NET_HTTP_ADD_HEADER_ERROR;
            }
        }

        if (!lws_http_is_redirected_to_get(wsi) && wsclient->isPost)
        {
            if (content_length != "0")
            {
                lws_client_http_body_pending(wsi, 1);
                lws_callback_on_writable(wsi);
            }
        }
        break;
    }

    case LWS_CALLBACK_RECEIVE_CLIENT_HTTP_READ:
    {
        if (in && len > 0)
        {
            spdlog::trace("http recv data, len:%zu\n", len);
            std::lock_guard<std::mutex> lock(wsclient->m_rmutex);
            wsclient->m_recvMsg.append(static_cast<char *>(in), len);
        }
        break;
    }

    case LWS_CALLBACK_RECEIVE_CLIENT_HTTP:
    {
        char buffer[DEFAULT_BUFFER_SIZE + LWS_PRE];
        char *px = buffer + LWS_PRE;
        int lenx = sizeof(buffer) - LWS_PRE;

        if (lws_fi_user_wsi_fi(wsi, "user_reject_at_rx"))
        {
            wsclient->setError(WEBSOCKETERR_LOCAL_NET_RECEIVE_ERROR, "User reject at receive");
            return WEBSOCKETERR_LOCAL_NET_RECEIVE_ERROR;
        }

        if (lws_http_client_read(wsi, &px, &lenx) < 0)
        {
            wsclient->setError(WEBSOCKETERR_LOCAL_NET_RECEIVE_ERROR, "HTTP client read failed");
            return WEBSOCKETERR_LOCAL_NET_RECEIVE_ERROR;
        }
        return 0;
    }

    case LWS_CALLBACK_CLIENT_HTTP_WRITEABLE:
    {
        spdlog::info("http writeable[in]\n");
        if (!wsclient->m_sendMsg.empty())
        {
            if (lws_http_is_redirected_to_get(wsi))
                break;

            lws_client_http_body_pending(wsi, 0);

            std::string sendData;
            {
                std::lock_guard<std::mutex> lock(wsclient->m_smutex);
                sendData = wsclient->m_sendMsg.front();
                wsclient->m_sendMsg.pop();
            }

            int dataLen = static_cast<int>(sendData.length());
            int bufLen = LWS_PRE + dataLen;

            // 使用普通数组而不是智能指针，避免在回调中的复杂性
            unsigned char *buffer = new unsigned char[bufLen];
            if (!buffer)
            {
                wsclient->setError(WEBSOCKETERR_MEMORY_ERROR, "Failed to allocate send buffer");
                return WEBSOCKETERR_MEMORY_ERROR;
            }

            memcpy(buffer + LWS_PRE, sendData.c_str(), dataLen);

            int result = lws_write(wsi, buffer + LWS_PRE, dataLen, LWS_WRITE_HTTP_FINAL);
            delete[] buffer; // 立即释放内存

            if (result < 0)
            {
                wsclient->setError(WEBSOCKETERR_SEND_FAILED, "lws_write failed");
                return WEBSOCKETERR_SEND_FAILED;
            }

            wsclient->m_session_data->msg_count++;
        }
        spdlog::info("http writeable[out]\n");
        break;
    }

    case LWS_CALLBACK_CLIENT_CONNECTION_ERROR:
    {
        wsclient->setError(WEBSOCKETERR_LOCAL_NET_CONNECT_FAILED, "HTTP connection error");
        wsclient->isBreak = true;
        if(len>0)
            spdlog::error("error: %s\n", static_cast<char *>(in));
        lws_cancel_service(lws_get_context(wsi));
        spdlog::error("connect error\n");
        break;
    }

    case LWS_CALLBACK_COMPLETED_CLIENT_HTTP:
    {
        wsclient->queueMessage(MessageType::DATA, wsclient->m_recvMsg);
        lws_cancel_service(lws_get_context(wsi));
        wsclient->isBreak = true;
        spdlog::debug("http connect completed\n");
        break;
    }

    default:
        break;
    }

    return lws_callback_http_dummy(wsi, reason, user, in, len);
}

// WebSocket回调函数
int wssCallback(struct lws *wsi,
                enum lws_callback_reasons reason,
                void *user,
                void *in,
                size_t len)
{
    CWSClient *wsclient = nullptr;
    const struct lws_protocols *protocols = lws_get_protocol(wsi);
    if (protocols && protocols[0].user)
    {
        wsclient = static_cast<CWSClient *>(protocols[0].user);
    }

    if (!wsclient)
    {
        spdlog::debug("wssCallback: wsclient is null (early callback)");
        return 0;  // 早期回调时返回0，不是错误
    }

    switch (reason)
    {
    case LWS_CALLBACK_PROTOCOL_INIT:
        break;
    case LWS_CALLBACK_WSI_DESTROY:
    {
        spdlog::debug("LWS_CALLBACK_WSI_DESTROY\n");
        break;
    }
    case LWS_CALLBACK_ESTABLISHED_CLIENT_HTTP:
    {
        char buf[128];
        lws_get_peer_simple(wsi, buf, sizeof(buf));
        int httpResponse = static_cast<int>(lws_http_client_http_response(wsi));

        // WebSocket 连接成功时返回 101 Switching Protocols
        // HTTP 连接成功时返回 200 OK
        if (httpResponse == 200 || httpResponse == 101)
        {
            wsclient->setError(0);
            spdlog::debug("HTTP/WebSocket connection established, response: {}", httpResponse);
        }
        else
        {
            wsclient->setError(httpResponse, "HTTP response: " + std::to_string(httpResponse));
        }
        lws_callback_on_writable(wsi);
        break;
    }
    case LWS_CALLBACK_CLIENT_ESTABLISHED:
    {
        spdlog::debug("Connected to server ok!\n");
        wsclient->m_stat = CLIENT_CONNECTED;
        wsclient->setError(0);

        // 检查是否有待发送的数据
        {
            std::lock_guard<std::mutex> lock(wsclient->m_smutex);
            if (!wsclient->m_sendMsg.empty())
            {
                spdlog::debug("Connection established, requesting writable callback for pending data\n");
                lws_callback_on_writable(wsi);
            }
        }
        break;
    }

    case LWS_CALLBACK_CLIENT_RECEIVE:
    {
        lws_validity_confirmed(wsi);
        if (in && len > 0)
        {
            // 将消息放入队列，而不是直接调用回调
            wsclient->m_recvMsg.append(static_cast<char *>(in), len);
            int final_fragment = lws_is_final_fragment(wsi);
            if (final_fragment)
            {
                wsclient->queueMessage(MessageType::DATA, wsclient->m_recvMsg);
                spdlog::debug("ws recv: %s\n", wsclient->m_recvMsg.c_str());
                wsclient->m_recvMsg.clear();
            }
            else
            {
                size_t remain = lws_remaining_packet_payload(wsi);
                spdlog::debug("remain:%ld\n", remain);
            }
        }
        break;
    }

    case LWS_CALLBACK_CLIENT_WRITEABLE:
    {
        spdlog::trace("LWS_CALLBACK_CLIENT_WRITEABLE triggered\n");
        lws_validity_confirmed(wsi);

        std::lock_guard<std::mutex> lock(wsclient->m_smutex);
        if (!wsclient->m_sendMsg.empty())
        {
            std::string sendData = wsclient->m_sendMsg.front();
            wsclient->m_sendMsg.pop();

            int dataLen = static_cast<int>(sendData.length());
            int bufLen = LWS_PRE + dataLen;

            // 使用普通数组而不是智能指针
            unsigned char *buffer = new unsigned char[bufLen];
            if (!buffer)
            {
                wsclient->setError(WEBSOCKETERR_MEMORY_ERROR, "Failed to allocate send buffer");
                return WEBSOCKETERR_MEMORY_ERROR;
            }

            memcpy(buffer + LWS_PRE, sendData.c_str(), dataLen);

            int result = lws_write(wsi, buffer + LWS_PRE, dataLen, wsclient->mWriteType);
            delete[] buffer; // 立即释放内存

            if (result < 0)
            {
                wsclient->setError(WEBSOCKETERR_SEND_FAILED, "lws_write failed");
                return WEBSOCKETERR_SEND_FAILED;
            }

            spdlog::trace("Sent %d bytes, remaining in queue: %zu\n", dataLen, wsclient->m_sendMsg.size());

            // 如果还有数据要发送，继续请求可写回调
            if (!wsclient->m_sendMsg.empty())
            {
                lws_callback_on_writable(wsclient->m_wsi);
            }
        }
        else
        {
            spdlog::debug("LWS_CALLBACK_CLIENT_WRITEABLE: send queue is empty\n");
        }
        spdlog::trace("LWS_CALLBACK_CLIENT_WRITEABLE[out]\n");
        break;
    }

    case LWS_CALLBACK_WS_PEER_INITIATED_CLOSE:
    {
        wsclient->m_stat = CLIENT_CLOSED;
        string lastResult = "{\"data\":\"{\\\"isEnd\\\":true}\"}";
        wsclient->queueMessage(MessageType::DATA, lastResult);
        break;
    }

    case LWS_CALLBACK_CLIENT_CLOSED:
    {
        spdlog::debug("WebSocket connection closed\n");
        wsclient->isBreak = true;

        if (wsclient->m_stat != CLIENT_CLOSED)
        {
            std::lock_guard<std::mutex> lock(wsclient->m_smutex);
            if (!wsclient->m_sendMsg.empty())
            {
                spdlog::warn("Connection closed with %zu unsent messages\n", wsclient->m_sendMsg.size());
                wsclient->queueError(WEBSOCKETERR_LOCAL_NET_CONNECT_FAILED, "Connection closed with unsent data");
            }
        }
        break;
    }

    case LWS_CALLBACK_CLIENT_CONNECTION_ERROR:
    {
        const char *error_msg = in ? static_cast<const char *>(in) : "Unknown error";
        spdlog::error("WebSocket connection error: %s\n", error_msg);
        wsclient->queueError(WEBSOCKETERR_LOCAL_NET_CONNECT_FAILED, 
                           std::string("WebSocket connection error: ") + error_msg);
        wsclient->isBreak = true;
        break;
    }

    default:
        break;
    }

    return lws_callback_http_dummy(wsi, reason, user, in, len);
}

// 构造函数
CWSClient::CWSClient() : CWSClient("ws") {}

CWSClient::CWSClient(std::string method)
{
    spdlog::debug("==================================================\n");
    spdlog::debug("CWSClient Constructor\n");
    spdlog::debug("Version: %s\n", WSC_VERSION);
    spdlog::debug("Default protocol: %s\n", method.c_str());
    spdlog::debug("==================================================\n");

    resetState();
    startMessageProcessor();
    
    spdlog::debug("CWSClient initialized successfully\n");
}

CWSClient::~CWSClient()
{
    spdlog::debug("==================================================\n");
    spdlog::debug("CWSClient Destructor[in]\n");
    
    try
    {
        // 销毁WebSocket连接
        wsDestroy();
        
        // 停止消息处理线程
        stopMessageProcessor();

        // Join消息处理线程
        if (m_messageProcessorThread.joinable())
        {
            spdlog::debug("Joining message processor thread...\n");
            m_messageProcessorThread.join();
            spdlog::debug("Message processor thread joined\n");
        }

        // Join工作线程
        if (mThread.joinable())
        {
            spdlog::debug("Joining worker thread...\n");
            mThread.join();
            spdlog::debug("Worker thread joined\n");
        }

        // 清理资源
        cleanup();
    }
    catch (const std::system_error &e)
    {
        spdlog::error("System error in destructor: %s (code: %d)\n", e.what(), e.code().value());
    }
    catch (const std::exception &e)
    {
        spdlog::error("Exception in destructor: %s\n", e.what());
    }
    catch (...)
    {
        spdlog::error("Unknown exception in destructor\n");
    }

    spdlog::debug("CWSClient Destructor[out]\n");
    spdlog::debug("==================================================\n");
}

bool CWSClient::parseUrl(const std::string& url) 
{
    if (url.empty())
    {
        spdlog::error("parseUrl: empty URL\n");
        return false;
    }

    // 创建一个临时的URL字符串副本，因为lws_parse_uri会修改它
    char* url_copy = strdup(url.c_str());
    if (!url_copy) 
    {
        spdlog::error("parseUrl: strdup failed\n");
        return false;
    }
    
    const char* prot = nullptr;
    const char* address = nullptr;
    const char* path = nullptr;
    int port = 0;
    
    if (lws_parse_uri(url_copy, &prot, &address, &port, &path) != 0) 
    {
        spdlog::error("parseUrl: lws_parse_uri failed for URL: %s\n", url.c_str());
        free(url_copy);
        return false;
    }
    
    m_prot = prot ? prot : "";
    m_ads = address ? address : "";
    if (path && strlen(path) > 0)
        m_path = (path[0] == '/') ? path : (std::string("/") + path);
    else
        m_path = "/";
    m_port = port;
    
    // 如果没有指定端口，根据协议设置默认端口
    if (m_port == 0) 
    {
        if (m_prot == "https" || m_prot == "wss") 
        {
            m_port = 443;
        } 
        else if (m_prot == "http" || m_prot == "ws") 
        {
            m_port = 80;
        }
    }
    
    free(url_copy);
    
    spdlog::debug("parseUrl: protocol=%s, address=%s, port=%d, path=%s\n", 
         m_prot.c_str(), m_ads.c_str(), m_port, m_path.c_str());
    
    return true;
}

void CWSClient::setCallback(const Callback &onresult, const ErrorCallback &onerror)
{
    mResultCallback = onresult;
    mErrorCallback = onerror;
}

void CWSClient::setConnectionTimeout(int timeout_ms)
{
    m_connect_timeout_ms = timeout_ms;
}

void CWSClient::setRetryCount(int retry_count)
{
    m_retry_count = retry_count;
}

void CWSClient::setBufferSize(size_t buffer_size)
{
    m_buffer_size = buffer_size;
}

int CWSClient::wsSetHeader(std::string h_name, std::string h_value)
{
    if (h_name.empty())
    {
        return WEBSOCKETERR_INVALID_HEADER_NAME;
    }

    m_headers[std::move(h_name)] = std::move(h_value);
    return 0;
}

int CWSClient::init(std::string name)
{
    spdlog::debug("lws init(%s)[in]\n", name.c_str());

    if (name.empty())
    {
        spdlog::error("init: protocol name is empty\n");
        setError(WEBSOCKETERR_LOCAL_NET_LWS_INIT_ERROR, "Protocol name is empty");
        return WEBSOCKETERR_LOCAL_NET_LWS_INIT_ERROR;
    }

    try
    {
        // 分配协议数组（需要2个，最后一个为NULL终止）
        m_protocols = std::unique_ptr<struct lws_protocols[]>(new struct lws_protocols[2]);
        if (!m_protocols)
        {
            setError(WEBSOCKETERR_LOCAL_NET_LWS_INIT_ERROR, "Failed to allocate protocols");
            return WEBSOCKETERR_LOCAL_NET_LWS_INIT_ERROR;
        }

        // 初始化协议配置
        memset(&m_ctx_info, 0, sizeof(m_ctx_info));
        memset(m_protocols.get(), 0, sizeof(struct lws_protocols) * 2);

        int connect_timeout_secs = 3;
        int timeout_secs = 15;

        // 根据协议类型配置
        if (name == "https")
        {
            m_protocols[0].name = "https";
            m_protocols[0].callback = &httpCallback;
            timeout_secs = 60 * 30;  // HTTP超时30分钟
            m_ctx_info.options = LWS_SERVER_OPTION_DO_SSL_GLOBAL_INIT;
        }
        else if (name == "http")
        {
            m_protocols[0].name = "http";
            m_protocols[0].callback = &httpCallback;
            timeout_secs = 60 * 30;  // HTTP超时30分钟
        }
        else if (name == "wss")
        {
            m_protocols[0].name = "wss";
            m_protocols[0].callback = &wssCallback;
            m_ctx_info.options = LWS_SERVER_OPTION_DO_SSL_GLOBAL_INIT;
        }
        else if (name == "ws")
        {
            m_protocols[0].name = "ws";
            m_protocols[0].callback = &wssCallback;
        }
        else
        {
            spdlog::error("Unsupported protocol: %s\n", name.c_str());
            setError(WEBSOCKETERR_LOCAL_NET_LWS_INIT_ERROR, "Unsupported protocol: " + name);
            return WEBSOCKETERR_LOCAL_NET_LWS_INIT_ERROR;
        }

        // 配置协议参数
        m_protocols[0].per_session_data_size = static_cast<int>(m_buffer_size);
        m_protocols[0].rx_buffer_size = static_cast<int>(m_buffer_size);
        m_protocols[0].id = 0;
        m_protocols[0].user = this;
        m_protocols[0].tx_packet_size = static_cast<int>(m_buffer_size * 100);

        // 初始化上下文信息
        m_ctx_info.port = CONTEXT_PORT_NO_LISTEN;
        m_ctx_info.iface = nullptr;
        m_ctx_info.protocols = m_protocols.get();
        m_ctx_info.gid = -1;
        m_ctx_info.uid = -1;
        m_ctx_info.connect_timeout_secs = connect_timeout_secs;
        m_ctx_info.timeout_secs = timeout_secs;
        m_ctx_info.keepalive_timeout = 60 * 5;  // Keep-alive 5分钟
        m_ctx_info.ka_time = 5;
        m_ctx_info.ka_interval = 5;
        m_ctx_info.ka_probes = 2;

        // 创建会话数据
        m_session_data = std::unique_ptr<session_data>(new session_data());
        if (!m_session_data)
        {
            setError(WEBSOCKETERR_MEMORY_ERROR, "Failed to allocate session data");
            return WEBSOCKETERR_MEMORY_ERROR;
        }

        spdlog::debug("lws init[out] - protocol: %s, buffer_size: %zu\n", name.c_str(), m_buffer_size);
        return 0;
    }
    catch (const std::exception &e)
    {
        spdlog::error("Exception in init: %s\n", e.what());
        setError(WEBSOCKETERR_LOCAL_NET_LWS_INIT_ERROR, "Exception in init: " + std::string(e.what()));
        return WEBSOCKETERR_LOCAL_NET_LWS_INIT_ERROR;
    }
    catch (...)
    {
        spdlog::error("Unknown exception in init\n");
        setError(WEBSOCKETERR_LOCAL_NET_LWS_INIT_ERROR, "Unknown exception in init");
        return WEBSOCKETERR_LOCAL_NET_LWS_INIT_ERROR;
    }
}

bool CWSClient::create()
{
    if (!m_protocols)
    {
        spdlog::error("Protocols not initialized\n");
        return false;
    }

    m_context = lws_create_context(&m_ctx_info);
    if (!m_context)
    {
        spdlog::error("lws create context error\n");
        setError(WEBSOCKETERR_LOCAL_NET_CONNECT_FAILED, "Failed to create lws context");
        return false;
    }

    spdlog::debug("lws create context ok\n");
    return true;
}

bool CWSClient::connect(const char *method, const char *path)
{
    if (!m_context)
    {
        spdlog::error("connect: context is NULL\n");
        setError(WEBSOCKETERR_LOCAL_NET_CONNECT_FAILED, "Context not initialized");
        return false;
    }

    spdlog::debug("connect host: %s:%d, protocol: %s\n", m_ads.c_str(), m_port, m_prot.c_str());

    std::string ads = m_ads;

#ifdef __ANDROID__
    // Android平台进行DNS解析
    ads = resolveDns(m_ads);
    if (ads.empty())
    {
        spdlog::error("DNS resolution failed for: %s\n", m_ads.c_str());
        setError(WEBSOCKETERR_DNS_ERROR, "DNS resolution failed for: " + m_ads);
        return false;
    }
    spdlog::debug("Using resolved IP: %s\n", ads.c_str());
#endif

    // 初始化连接信息
    memset(&m_conn_info, 0, sizeof(m_conn_info));
    m_conn_info.context = m_context;
    m_conn_info.address = ads.c_str();
    m_conn_info.port = m_port;
    m_conn_info.path = m_path.c_str();
    m_conn_info.host = m_ads.c_str();
    m_conn_info.protocol = m_protocols[0].name;
    m_conn_info.retry_and_idle_policy = &retry;

    // 根据协议类型设置SSL选项
    if (m_prot == "https")
    {
        m_conn_info.method = method;
        m_conn_info.ssl_connection = LCCSCF_USE_SSL | 
                                       LCCSCF_ALLOW_SELFSIGNED | 
                                       LCCSCF_SKIP_SERVER_CERT_HOSTNAME_CHECK;
    }
    else if (m_prot == "http")
    {
        m_conn_info.method = method;
    }
    else if (m_prot == "wss")
    {
        m_conn_info.ssl_connection = LCCSCF_USE_SSL | LCCSCF_ALLOW_INSECURE;
    }

    // 创建客户端连接
    spdlog::debug("Creating lws client connection...\n");
    m_wsi = lws_client_connect_via_info(&m_conn_info);
    if (!m_wsi)
    {
        spdlog::error("lws_client_connect_via_info failed!\n");
        setError(WEBSOCKETERR_LOCAL_NET_CONNECT_FAILED, "Failed to create client connection");
        return false;
    }

    spdlog::debug("lws client connection created successfully\n");
    return true;
}

int CWSClient::Recv(int wait_time)
{
    spdlog::debug("lws recv, wait_time: %d\n", wait_time);

    while (!isBreak)
    {
        int result = lws_service(m_context, wait_time);
        if (result < 0)
        {
            spdlog::error("lws_service failed: %d\n", result);
            setError(WEBSOCKETERR_LOCAL_NET_RECEIVE_ERROR, "lws_service failed");
            break;
        }
    }

    return m_lastError;
}

void *WSpthreadFunc(void *arg)
{
    CWSClient *wsClient = static_cast<CWSClient *>(arg);
    if (!wsClient)
    {
        spdlog::error("wsClient is NULL\n");
        return nullptr;
    }

    // 使用互斥锁安全地获取 context
    struct lws_context *context = nullptr;
    {
        std::lock_guard<std::mutex> lock(wsClient->m_lws_mutex);
        if (!wsClient->m_wsi)
        {
            spdlog::error("m_wsi is NULL, connection may not be established yet\n");
            return nullptr;
        }

        context = lws_get_context(wsClient->m_wsi);
        if (!context)
        {
            spdlog::error("lws context is NULL\n");
            return nullptr;
        }
    }

    wsClient->isThreadExit = false;

    while (!wsClient->isBreak)
    {
        int ret = lws_service(context, 0);
        if (ret < 0)
        {
            spdlog::error("lws_service failed in thread: %d\n", ret);
            break;
        }

        // 短暂休眠避免CPU占用过高
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    
    wsClient->isThreadExit = true;
    spdlog::debug("WSpthreadFunc out\n");
    return nullptr;
}

int CWSClient::RecvAsync(int wait_time)
{
    spdlog::debug("RecvAsync[in], wait_time: %d\n", wait_time);
    m_waittime = wait_time;

    // 等待之前的线程结束
    if (mThread.joinable())
    {
        if (!mThreadJoined.exchange(true))
        {
            spdlog::debug("Waiting for previous thread to finish...\n");
            mThread.join();
        }
    }

    mThreadJoined = false;

    try
    {
        std::thread t(WSpthreadFunc, this);
        if (!t.joinable())
        {
            spdlog::error("Failed to create receive thread - thread not joinable\n");
            setError(WEBSOCKETERR_LOCAL_NET_RECEIVE_ERROR, "Failed to create receive thread");
            return WEBSOCKETERR_LOCAL_NET_RECEIVE_ERROR;
        }
        
        mThread = std::move(t);
        spdlog::debug("Receive thread created successfully\n");
    }
    catch (const std::system_error &e)
    {
        spdlog::error("System error creating thread: %s\n", e.what());
        setError(WEBSOCKETERR_LOCAL_NET_RECEIVE_ERROR, "System error creating thread: " + std::string(e.what()));
        return WEBSOCKETERR_LOCAL_NET_RECEIVE_ERROR;
    }
    catch (const std::exception &e)
    {
        spdlog::error("Exception creating thread: %s\n", e.what());
        setError(WEBSOCKETERR_LOCAL_NET_RECEIVE_ERROR, "Exception creating thread: " + std::string(e.what()));
        return WEBSOCKETERR_LOCAL_NET_RECEIVE_ERROR;
    }

    spdlog::debug("RecvAsync[out]\n");
    return 0;
}

int CWSClient::send(std::string data)
{
    if (data.empty())
    {
        spdlog::warn("send: empty data\n");
        return 0;
    }

    if (!m_wsi || !m_context)
    {
        spdlog::error("send: connection not available\n");
        return WEBSOCKETERR_CLOUD_CONNECT_FAILED;
    }

    // 在锁保护下添加到发送队列
    {
        std::lock_guard<std::mutex> lock(m_smutex);
        m_sendMsg.push(std::move(data));
        spdlog::trace("lws send, queue size: %zu\n", m_sendMsg.size());
        
        if (m_wsi)
        {
            lws_callback_on_writable(m_wsi);
        }
    }

    // 唤醒lws_service
    if (m_context)
    {
        lws_cancel_service(m_context);
    }

    return 0;
}

std::string CWSClient::getRecvMsg()
{
    std::lock_guard<std::mutex> lock(m_rmutex);
    std::string data = std::move(m_recvMsg);
    m_recvMsg.clear();
    return data;
}

void CWSClient::destroy()
{
    spdlog::debug("lws destroy[in]\n");
    
    // 设置断开标志
    isBreak = true;
    m_stat = CLIENT_CLOSED;

    // 取消lws服务
    if (m_context)
    {
        lws_cancel_service(m_context);
    }

    // 等待工作线程结束，最多等待3秒
    if (!isThreadExit)
    {
        spdlog::debug("Waiting for worker thread to exit...\n");
        auto end_time = std::chrono::steady_clock::now() + std::chrono::milliseconds(3000);
        while (!isThreadExit && std::chrono::steady_clock::now() < end_time)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        
        if (!isThreadExit)
        {
            spdlog::warn("Worker thread did not exit within timeout\n");
        }
    }

    // Join工作线程
    if (mThread.joinable() && !mThreadJoined.exchange(true))
    {
        try
        {
            mThread.join();
            spdlog::debug("Worker thread joined successfully\n");
        }
        catch (const std::system_error &e)
        {
            spdlog::error("Worker thread join failed: %s\n", e.what());
        }
    }

    // 销毁lws上下文
    {
        std::lock_guard<std::mutex> lock(m_lws_mutex);
        if (m_context)
        {
            lws_context_destroy(m_context);
            m_context = nullptr;
            spdlog::debug("lws context destroyed\n");
        }
        m_wsi = nullptr;
    }

    // 清理发送队列
    {
        std::lock_guard<std::mutex> lock(m_smutex);
        std::queue<std::string> empty;
        std::swap(m_sendMsg, empty);
    }

    // 清理接收缓冲区
    {
        std::lock_guard<std::mutex> lock(m_rmutex);
        m_recvMsg.clear();
    }

    m_stat = CLIENT_IDLE;
    spdlog::debug("lws destroy[out]\n");
}

void CWSClient::cleanup()
{
    m_session_data.reset();
    m_protocols.reset();
    m_headers.clear();
    m_stat = CLIENT_IDLE;
    m_lastError = 0;
}

void CWSClient::resetState()
{
    isBreak = false;
    mThreadJoined = false;
    isThreadExit = true;
    m_messageProcessorExit = false;
    m_stat = CLIENT_IDLE;
    m_lastError = 0;
    m_current_retry = 0;
    m_last_connect_attempt = std::chrono::steady_clock::now();
}

// 消息队列处理
void CWSClient::queueMessage(MessageType type, const std::string &data)
{
    std::lock_guard<std::mutex> lock(m_messageQueueMutex);
    m_messageQueue.emplace(type, data);
    m_messageQueueCV.notify_one();
}

void CWSClient::queueError(int error, const std::string &message)
{
    std::lock_guard<std::mutex> lock(m_messageQueueMutex);
    m_messageQueue.emplace(MessageType::ERROR_TYPE, error, message);
    m_messageQueueCV.notify_one();
}

void CWSClient::processMessageQueue()
{
    spdlog::debug("Message processor thread started\n");
    
    while (!m_messageProcessorExit)
    {
        Message msg(MessageType::DATA);
        bool hasMessage = false;

        {
            std::unique_lock<std::mutex> lock(m_messageQueueMutex);
            if (m_messageQueueCV.wait_for(lock, std::chrono::milliseconds(100),
                                          [this]
                                          { return !m_messageQueue.empty() || m_messageProcessorExit; }))
            {
                if (!m_messageQueue.empty() && !m_messageProcessorExit)
                {
                    msg = std::move(m_messageQueue.front());
                    m_messageQueue.pop();
                    hasMessage = true;
                }
            }
        }

        if (hasMessage)
        {
            switch (msg.type)
            {
            case MessageType::DATA:
                if (mResultCallback && !msg.data.empty())
                {
                    safeCallback(mResultCallback, msg.data.c_str(), static_cast<int>(msg.data.length()));
                }
                break;

            case MessageType::ERROR_TYPE:
                if (mErrorCallback)
                {
                    if (m_lastError == 0)
                    {
                        m_lastError = msg.error;
                    }
                    safeErrorCallback(mErrorCallback, msg.errorMessage.c_str(), m_lastError);
                }
                break;

            case MessageType::CONNECTION_STATUS:
                spdlog::debug("Connection status change\n");
                break;
                
            default:
                spdlog::warn("Unknown message type: %d\n", static_cast<int>(msg.type));
                break;
            }
        }
    }
    
    spdlog::debug("Message processor thread exited\n");
}

void CWSClient::startMessageProcessor()
{
    m_messageProcessorThread = std::thread(&CWSClient::messageProcessorThreadFunc, this);
}

void CWSClient::stopMessageProcessor()
{
    m_messageProcessorExit = true;
    m_messageQueueCV.notify_all();
}

void CWSClient::messageProcessorThreadFunc()
{
    processMessageQueue();
}

int CWSClient::wsHttpPost(const std::string &_url, const std::string &_data, std::string &rlt)
{
    spdlog::debug("lws HttpPost[in], url: %s, data size: %zu\n", _url.c_str(), _data.size());

    if (!isValidUrl(_url))
    {
        spdlog::error("Invalid URL: %s\n", _url.c_str());
        setError(WEBSOCKETERR_CLOUD_GENERAL_FAILED, "Invalid URL: " + _url);
        return WEBSOCKETERR_CLOUD_GENERAL_FAILED;
    }

    m_url = _url;
    isPost = true;
    resetState();

    if (!parseUrl(_url))
    {
        spdlog::error("URL parse failed: %s\n", _url.c_str());
        setError(WEBSOCKETERR_CLOUD_GENERAL_FAILED, "URL parse failed");
        return WEBSOCKETERR_CLOUD_GENERAL_FAILED;
    }

    int ret = init(m_prot);
    if (ret != 0)
    {
        spdlog::error("Init failed with error: %d\n", ret);
        return ret;
    }

    if (!create())
    {
        spdlog::error("Create context failed\n");
        cleanup();
        return WEBSOCKETERR_LOCAL_NET_CONNECT_FAILED;
    }

    if (!connect("POST", nullptr))
    {
        spdlog::error("Connect failed\n");
        destroy();
        cleanup();
        return WEBSOCKETERR_LOCAL_NET_CONNECT_FAILED;
    }

    if (!_data.empty())
    {
        ret = send(_data);
        if (ret != 0)
        {
            spdlog::error("Send data failed: %d\n", ret);
        }
    }

    Recv(0);
    rlt = getRecvMsg();

    isThreadExit = true;
    destroy();
    cleanup();
    
    spdlog::debug("lws HttpPost[out], error: %d, response size: %zu\n", m_lastError, rlt.size());
    return m_lastError;
}

int CWSClient::wsHttpGet(const std::string &_url, std::string &rlt)
{
    spdlog::debug("lws HttpGet[in], url: %s\n", _url.c_str());

    if (!isValidUrl(_url))
    {
        spdlog::error("Invalid URL: %s\n", _url.c_str());
        setError(WEBSOCKETERR_CLOUD_GENERAL_FAILED, "Invalid URL: " + _url);
        return WEBSOCKETERR_CLOUD_GENERAL_FAILED;
    }

    m_url = _url;
    isPost = false;
    resetState();

    if (!parseUrl(_url))
    {
        spdlog::error("URL parse failed: %s\n", _url.c_str());
        setError(WEBSOCKETERR_CLOUD_GENERAL_FAILED, "URL parse failed");
        return WEBSOCKETERR_CLOUD_GENERAL_FAILED;
    }

    int ret = init(m_prot);
    if (ret != 0)
    {
        spdlog::error("Init failed with error: %d\n", ret);
        return ret;
    }

    if (!create())
    {
        spdlog::error("Create context failed\n");
        cleanup();
        return WEBSOCKETERR_LOCAL_NET_CONNECT_FAILED;
    }

    if (!connect("GET", nullptr))
    {
        spdlog::error("Connect failed\n");
        destroy();
        cleanup();
        return WEBSOCKETERR_LOCAL_NET_CONNECT_FAILED;
    }

    Recv(0);
    rlt = getRecvMsg();
    
    isThreadExit = true;
    destroy();
    cleanup();
    
    spdlog::debug("lws HttpGet[out], error: %d, response size: %zu\n", m_lastError, rlt.size());
    return m_lastError;
}

int CWSClient::wsCreatConnection(const std::string &_url, std::string &rlt)
{
    spdlog::debug("lws wsCreatConnection[in], url: %s\n", _url.c_str());

    if (!isValidUrl(_url))
    {
        spdlog::error("Invalid URL: %s\n", _url.c_str());
        setError(WEBSOCKETERR_LOCAL_NET_CONNECT_FAILED, "Invalid URL: " + _url);
        return WEBSOCKETERR_LOCAL_NET_CONNECT_FAILED;
    }

    m_url = _url;
    resetState();

    // 清理旧数据
    {
        std::lock_guard<std::mutex> lock(m_smutex);
        std::queue<std::string> empty;
        std::swap(m_sendMsg, empty);
    }

    {
        std::lock_guard<std::mutex> lock(m_rmutex);
        m_recvMsg.clear();
    }

    if (!parseUrl(_url))
    {
        spdlog::error("URL parse failed: %s\n", _url.c_str());
        setError(WEBSOCKETERR_LOCAL_NET_CONNECT_FAILED, "URL parse failed");
        return WEBSOCKETERR_LOCAL_NET_CONNECT_FAILED;
    }

    int ret = init(m_prot);
    if (ret != 0)
    {
        spdlog::error("Init failed with error: %d\n", ret);
        return ret;
    }

    if (!create())
    {
        spdlog::error("Create context failed\n");
        isBreak = true;
        cleanup();
        return WEBSOCKETERR_LOCAL_NET_CONNECT_FAILED;
    }

    if (!connect(m_prot.c_str(), nullptr))
    {
        spdlog::error("Connect failed\n");
        isBreak = true;
        destroy();
        cleanup();
        return WEBSOCKETERR_LOCAL_NET_CONNECT_FAILED;
    }

    // 等待连接建立
    auto start_time = std::chrono::steady_clock::now();
    while (m_stat != CLIENT_CONNECTED && !isBreak)
    {
        lws_service(m_context, 50);

        // 检查连接超时
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start_time).count();
        if (elapsed > m_connect_timeout_ms)
        {
            spdlog::error("WebSocket connection timeout after %lld ms\n", elapsed);
            setError(WEBSOCKETERR_TIMEOUT, "WebSocket connection timeout");
            isBreak = true;
            return WEBSOCKETERR_TIMEOUT;
        }
    }

    if (isBreak)
    {
        spdlog::error("ws connect failed\n");
        if (m_lastError == 0)
        {
            m_lastError = WEBSOCKETERR_LOCAL_NET_CONNECT_FAILED;
        }
        return m_lastError;
    }

    RecvAsync(0);
    spdlog::debug("lws wsCreatConnection[out]\n");
    return m_lastError;
}

int CWSClient::wsSend(const std::string &data, bool isStop)
{
    if (!m_wsi || isBreak)
    {
        spdlog::error("wsSend: Connection not available, wsi={}, isBreak={}", static_cast<void*>(m_wsi), isBreak.load());
        setError(WEBSOCKETERR_CLOUD_CONNECT_FAILED, "Connection not available");
        return WEBSOCKETERR_CLOUD_CONNECT_FAILED;
    }

    if (m_stat != CLIENT_CONNECTED)
    {
        spdlog::error("wsSend: Connection not established, status=%d\n", static_cast<int>(m_stat));
        setError(WEBSOCKETERR_CLOUD_CONNECT_FAILED, "Connection not established");
        return WEBSOCKETERR_CLOUD_CONNECT_FAILED;
    }

    spdlog::trace("wsSend: connection status = %d, data size = %zu\n", static_cast<int>(m_stat), data.size());
    mWriteType = LWS_WRITE_TEXT;

    return send(data);
}

int CWSClient::wsSendBinary(const std::string &data)
{
    if (!m_wsi || isBreak)
    {
        spdlog::error("wsSendBinary: Connection not available, wsi={}, isBreak={}", static_cast<void*>(m_wsi), isBreak.load());
        setError(WEBSOCKETERR_CLOUD_CONNECT_FAILED, "Connection not available");
        return WEBSOCKETERR_CLOUD_CONNECT_FAILED;
    }

    if (m_stat != CLIENT_CONNECTED)
    {
        spdlog::error("wsSendBinary: Connection not established, status=%d\n", static_cast<int>(m_stat));
        setError(WEBSOCKETERR_CLOUD_CONNECT_FAILED, "Connection not established");
        return WEBSOCKETERR_CLOUD_CONNECT_FAILED;
    }

    spdlog::trace("wsSendBinary: connection status = %d, data size = %zu\n", static_cast<int>(m_stat), data.size());
    mWriteType = LWS_WRITE_BINARY;

    return send(data);
}

int CWSClient::wsRecv(std::string &resultRecv)
{
    if (!m_wsi || isBreak)
    {
        setError(WEBSOCKETERR_CLOUD_CONNECT_FAILED, "Connection not available");
        return WEBSOCKETERR_CLOUD_CONNECT_FAILED;
    }

    resultRecv = getRecvMsg();
    return 0;
}

void CWSClient::wsDestroy()
{
    if (m_context)
    {
        isBreak = true;
        destroy();
    }
}

void CWSClient::killConnect()
{
    spdlog::debug("lws killConnect[in]\n");
    
    std::lock_guard<std::mutex> lock(m_lws_mutex);
    if (m_wsi && !isBreak)
    {
        isBreak = true;
        
        // 关闭连接，libwebsockets会处理状态检查
        lws_close_free_wsi(m_wsi, LWS_CLOSE_STATUS_NORMAL, "normal close");
        m_wsi = nullptr;

        // 等待关闭完成
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    
    spdlog::debug("lws killConnect[out]\n");
}

void CWSClient::setError(int error, const std::string &message)
{
    m_lastError = error;
    if (!message.empty())
    {
        spdlog::error("WSClient Error: {}", message);
    }
}

void CWSClient::handleConnectionError()
{
    if (m_current_retry < m_retry_count)
    {
        m_current_retry++;
        spdlog::debug("Retrying connection, attempt %d/%d\n", m_current_retry, m_retry_count);

        // 指数退避重试
        int delay_ms = 1000 * (1 << (m_current_retry - 1));
        std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));

        // 重新连接逻辑
        // ...
    }
    else
    {
        //setError(WEBSOCKETERR_LOCAL_NET_CONNECT_FAILED, "Max retry attempts reached");
    }
}

bool CWSClient::isValidUrl(const std::string &url) const
{
    if (url.empty())
    {
        return false;
    }

    // 简单的URL格式检查
    std::regex url_pattern(R"((https?|wss?)://[^\s/$.?#].[^\s]*)");
    return std::regex_match(url, url_pattern);
}

std::string CWSClient::resolveDns(const std::string &hostname)
{
    if (hostname.empty())
    {
        spdlog::error("resolveDns: empty hostname\n");
        return "";
    }

    spdlog::debug("resolveDns: resolving %s\n", hostname.c_str());

    try
    {
        auto dns_task = std::async(std::launch::async, [hostname]() -> std::string
        {
            struct addrinfo hints{};
            struct addrinfo *res = nullptr;
            std::string ip;
            
            memset(&hints, 0, sizeof(hints));
            hints.ai_family = AF_UNSPEC;
            hints.ai_socktype = SOCK_STREAM;
            hints.ai_flags = AI_ADDRCONFIG;
            
            int ret = getaddrinfo(hostname.c_str(), nullptr, &hints, &res);
            
            if (ret == 0 && res != nullptr) 
            {
                void *addr = nullptr;
                char ipstr[INET6_ADDRSTRLEN] = {0};
                
                if (res->ai_family == AF_INET) 
                {
                    struct sockaddr_in *ipv4 = reinterpret_cast<struct sockaddr_in *>(res->ai_addr);
                    addr = &(ipv4->sin_addr);
                    inet_ntop(res->ai_family, addr, ipstr, sizeof(ipstr));
                    ip = ipstr;
                } 
                else if (res->ai_family == AF_INET6) 
                {
                    struct sockaddr_in6 *ipv6 = reinterpret_cast<struct sockaddr_in6 *>(res->ai_addr);
                    addr = &(ipv6->sin6_addr);
                    inet_ntop(res->ai_family, addr, ipstr, sizeof(ipstr));
                    ip = ipstr;
                }
                
                freeaddrinfo(res);
            }
            else
            {
                spdlog::error("getaddrinfo failed: %d\n", ret);
            }
            
            return ip;
        });

        // 等待DNS解析完成，超时时间为3秒
        auto status = dns_task.wait_for(std::chrono::seconds(3));
        if (status == std::future_status::timeout)
        {
            spdlog::error("DNS resolution timeout for: %s\n", hostname.c_str());
            return "";
        }

        std::string result = dns_task.get();
        if (result.empty())
        {
            spdlog::error("DNS resolution failed for: %s\n", hostname.c_str());
        }
        else
        {
            spdlog::debug("DNS resolved: %s -> %s\n", hostname.c_str(), result.c_str());
        }
        
        return result;
    }
    catch (const std::exception &e)
    {
        spdlog::error("DNS resolution exception for %s: %s\n", hostname.c_str(), e.what());
        return "";
    }
}

void CWSClient::safeCallback(const Callback &callback, const char *data, int len)
{
    if (callback && data && len > 0)
    {
        try
        {
            callback(data, len);
        }
        catch (const std::exception &e)
        {
            spdlog::error("Callback exception: %s\n", e.what());
        }
    }
}

void CWSClient::safeErrorCallback(const ErrorCallback &callback, const char *message, int error)
{
    if (callback && message)
    {
        try
        {
            callback(message, error);
        }
        catch (const std::exception &e)
        {
            spdlog::error("Error callback exception: %s\n", e.what());
        }
    }
}