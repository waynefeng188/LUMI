#ifndef _CLIENT
#define _CLIENT
 
#include <iostream>
#include <fstream>
#include <stack>
#include <queue>
#include <signal.h>
#include <thread>
#include <mutex>
#include <map>
#include <functional>
#include <atomic>
#include <memory>
#include <condition_variable>
#include <chrono>
#include "libwebsockets.h"
 
 
#define MAX_PAYLOAD_SIZE  8 * 1024   
#define DEFAULT_BUFFER_SIZE 5120
#define MAX_RETRY_COUNT 3
#define CONNECTION_TIMEOUT_MS 3000
#define DNS_CHECK_INTERVAL_SEC 10

// 错误码定义
typedef enum {
    SUCCESS = 0,
    INIT_FAILED,
    CONNECT_FAILED,
    SEND_FAILED,
    RECV_FAILED,
    TIMEOUT,
    INVALID_STATE,
    MEMORY_ERROR,
    DNS_ERROR,
    SSL_ERROR
} WSClientError;

// 消息类型
enum class MessageType {
    DATA,
    ERROR_TYPE,
    CONNECTION_STATUS
};

// 消息结构
struct Message {
    MessageType type;
    std::string data;
    int error;
    std::string errorMessage;
    
    Message(MessageType t, const std::string& d = "") 
        : type(t), data(d), error(0) {}
    
    Message(MessageType t, int err, const std::string& msg = "") 
        : type(t), error(err), errorMessage(msg) {}
};

typedef struct session_data {
    int msg_count;
    unsigned char* buf;
    size_t buf_size;
    
    session_data() : msg_count(0), buf(nullptr), buf_size(0) {}
    ~session_data() {
        if (buf) {
            delete[] buf;
            buf = nullptr;
        }
    }
} session_data, *SESSIONDATA;

typedef enum
{
    CLIENT_IDLE,
    CLIENT_CONNECTING,
    CLIENT_CONNECTED,
    CLIENT_AWAITING_SEND,
    CLIENT_COMPLETE_RECV,
    CLIENT_CLOSED,
    CLIENT_ERROR
}TSTAT;

// 智能指针包装器
class WSClientRAII {
public:
    WSClientRAII() = default;
    ~WSClientRAII() = default;
    
    // 禁用拷贝
    WSClientRAII(const WSClientRAII&) = delete;
    WSClientRAII& operator=(const WSClientRAII&) = delete;
    
    // 允许移动
    WSClientRAII(WSClientRAII&&) = default;
    WSClientRAII& operator=(WSClientRAII&&) = default;
};

class CWSClient : public WSClientRAII
{
public:
    CWSClient();
    explicit CWSClient(std::string method);
    ~CWSClient();

    // 禁用拷贝构造和赋值
    CWSClient(const CWSClient&) = delete;
    CWSClient& operator=(const CWSClient&) = delete;

    using Callback = std::function<void(const char *, int)>;
    using ErrorCallback = std::function<void(const char *, int)>;
    
    void setCallback(const Callback &onresult, const ErrorCallback &onerror);

    // 配置方法
    int wsSetHeader(std::string h_name, std::string h_value);
    void setConnectionTimeout(int timeout_ms);
    void setRetryCount(int retry_count);
    void setBufferSize(size_t buffer_size);
    
    // HTTP方法
    int wsHttpPost(const std::string &_url, const std::string &_data, std::string &rlt);
    int wsHttpGet(const std::string& _url, std::string& rlt);
    
    // WebSocket方法
    int wsCreatConnection(const std::string& _url, std::string& rlt);
    int wsSend(const std::string& data, bool isStop = false);
    int wsSendBinary(const std::string& data);
    int wsRecv(std::string& resultRecv);
    
    // 连接管理
    void wsDestroy();
    void killConnect();
    
    // 状态查询
    bool isConnected() const { return m_stat == CLIENT_CONNECTED; }
    bool isConnecting() const { return m_stat == CLIENT_CONNECTING; }
    bool isBroken() const { return isBreak; }
    TSTAT getStatus() const { return m_stat; }
    int getLastError() const { return m_lastError; }

    // 友元函数声明
    friend int httpCallback(struct lws *wsi, 
                           enum lws_callback_reasons reason, 
                           void *user, 
                           void *in, 
                           size_t len);
    
    friend int wssCallback(struct lws *wsi, 
                          enum lws_callback_reasons reason, 
                          void *user, 
                          void *in, 
                          size_t len);

    friend void* WSpthreadFunc(void* arg);

private:
    // 初始化方法
    int init(std::string name);
    bool create();
    bool connect(const char* method, const char* path);
    
    // 数据收发方法
    int Recv(int wait_time);
    int RecvAsync(int wait_time);
    int send(std::string data);
    std::string getRecvMsg();
    
    // 资源管理
    void destroy();
    void cleanup();
    void resetState();
    
    // 线程相关
    void dnsMonitorThreadFunc();
    void startDnsMonitor(std::string& method);
    void stopDnsMonitor();
    void messageProcessorThreadFunc();
    void startMessageProcessor();
    void stopMessageProcessor();
    
    // 错误处理
    void setError(int error, const std::string& message = "");
    void handleConnectionError();
    
    // 消息队列处理
    void queueMessage(MessageType type, const std::string& data = "");
    void queueError(int error, const std::string& message = "");
    void processMessageQueue();
    
    // 工具方法
    bool isValidUrl(const std::string& url) const;
    bool parseUrl(const std::string& url);
    std::string resolveDns(const std::string& hostname);
    void safeCallback(const Callback& callback, const char* data, int len);
    void safeErrorCallback(const ErrorCallback& callback, const char* message, int error);

private:
    // 回调函数
    Callback mResultCallback;
    ErrorCallback mErrorCallback;
    
    // 状态管理
    std::atomic<bool> isBreak{false};
    std::atomic<bool> mThreadJoined{false};
    std::atomic<bool> m_messageProcessorExit{false};
    std::atomic<TSTAT> m_stat{CLIENT_IDLE};
    int m_lastError;
    
    // 配置参数
    std::string m_url;
    std::string m_prot;
    std::string m_ads;
    std::string m_path;
    int m_port{0};
    int m_connect_timeout_ms{CONNECTION_TIMEOUT_MS};
    int m_retry_count{MAX_RETRY_COUNT};
    size_t m_buffer_size{DEFAULT_BUFFER_SIZE};
    
    // HTTP相关
    bool isPost{false};
    const char* content_type{"application/json; charset=utf-8"};
    std::map<std::string, std::string> m_headers;
    
    // 数据缓冲区
    std::queue<std::string> m_sendMsg;
    std::string m_recvMsg;
    std::mutex m_rmutex;
    std::mutex m_smutex;
    std::mutex m_lws_mutex;
    std::condition_variable m_send_cv;
    
    // 消息队列
    std::queue<Message> m_messageQueue;
    std::mutex m_messageQueueMutex;
    std::condition_variable m_messageQueueCV;
    
    // libwebsockets相关
    std::unique_ptr<session_data> m_session_data;
    std::unique_ptr<struct lws_protocols[]> m_protocols;
    struct lws_context_creation_info m_ctx_info{};
    struct lws_context* m_context{nullptr};
    struct lws_client_connect_info m_conn_info{};
    struct lws* m_wsi{nullptr};
    lws_write_protocol mWriteType;

    // 线程管理
    std::thread mThread;
    std::thread m_messageProcessorThread;
    std::atomic<bool> isThreadExit{false};
    int m_waittime{0};
    
    // 连接重试
    int m_current_retry{0};
    std::chrono::steady_clock::time_point m_last_connect_attempt;
};
 
#endif