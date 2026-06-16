#include <algorithm>
#include <atomic>
#include <sstream>
#include <string>

#include "Buffer.h"
#include "InetAddress.h"
#include "Logger.h"
#include "TcpConnection.h"
#include "TcpServer.h"

class HttpHealthServer
{
public:
    HttpHealthServer(EventLoop *loop, const InetAddress &addr, const std::string &name)
        : server_(loop, addr, name)
        , activeConnections_(0)
        , totalConnections_(0)
        , receivedMessages_(0)
        , parseErrors_(0)
    {
        server_.setConnectionCallback(
            std::bind(&HttpHealthServer::onConnection, this, std::placeholders::_1));
        server_.setMessageCallback(
            std::bind(&HttpHealthServer::onMessage, this, std::placeholders::_1,
                      std::placeholders::_2, std::placeholders::_3));
        server_.setThreadNum(3);
    }

    void start()
    {
        server_.start();
    }

private:
    static const size_t kMaxRequestSize = 8 * 1024;

    void onConnection(const TcpConnectionPtr &conn)
    {
        // 连接回调可能运行在不同 IO 线程，示例层使用原子计数保持统计独立。
        if (conn->connected())
        {
            activeConnections_.fetch_add(1);
            totalConnections_.fetch_add(1);
            LOG_INFO("HTTP connection UP : %s", conn->peerAddress().toIpPort().c_str());
        }
        else
        {
            activeConnections_.fetch_sub(1);
            LOG_INFO("HTTP connection DOWN : %s", conn->peerAddress().toIpPort().c_str());
        }
    }

    void onMessage(const TcpConnectionPtr &conn, Buffer *buf, Timestamp)
    {
        static const char kHeaderEnd[] = "\r\n\r\n";
        const char *begin = buf->peek();
        const char *end = begin + buf->readableBytes();
        const char *headerEnd = std::search(begin, end, kHeaderEnd, kHeaderEnd + 4);

        if (headerEnd == end)
        {
            if (buf->readableBytes() > kMaxRequestSize)
            {
                rejectBadRequest(conn, buf);
            }
            return;
        }

        const size_t requestLength = static_cast<size_t>(headerEnd + 4 - begin);
        const std::string request = buf->retrieveAsString(requestLength);
        receivedMessages_.fetch_add(1);

        std::istringstream requestStream(request.substr(0, request.find("\r\n")));
        std::string method;
        std::string path;
        std::string version;
        std::string extra;
        requestStream >> method >> path >> version >> extra;

        if (method.empty() || path.empty() || !extra.empty() ||
            (version != "HTTP/1.1" && version != "HTTP/1.0") ||
            method != "GET")
        {
            parseErrors_.fetch_add(1);
            conn->send(buildResponse("400 Bad Request", "{\"error\":\"bad_request\"}"));
        }
        else if (path == "/health")
        {
            conn->send(buildResponse("200 OK", healthBody()));
        }
        else
        {
            conn->send(buildResponse("404 Not Found", "{\"error\":\"not_found\"}"));
        }
        conn->shutdown();
    }

    void rejectBadRequest(const TcpConnectionPtr &conn, Buffer *buf)
    {
        buf->retrieveAll();
        receivedMessages_.fetch_add(1);
        parseErrors_.fetch_add(1);
        conn->send(buildResponse("400 Bad Request", "{\"error\":\"bad_request\"}"));
        conn->shutdown();
    }

    std::string healthBody() const
    {
        std::ostringstream body;
        body << "{\"status\":\"ok\""
             << ",\"active_connections\":" << activeConnections_.load()
             << ",\"total_connections\":" << totalConnections_.load()
             << ",\"received_messages\":" << receivedMessages_.load()
             << ",\"parse_errors\":" << parseErrors_.load()
             << "}";
        return body.str();
    }

    static std::string buildResponse(const std::string &status, const std::string &body)
    {
        std::ostringstream response;
        response << "HTTP/1.1 " << status << "\r\n"
                 << "Content-Type: application/json\r\n"
                 << "Content-Length: " << body.size() << "\r\n"
                 << "Connection: close\r\n"
                 << "\r\n"
                 << body;
        return response.str();
    }

    TcpServer server_;
    std::atomic<int64_t> activeConnections_;
    std::atomic<uint64_t> totalConnections_;
    std::atomic<uint64_t> receivedMessages_;
    std::atomic<uint64_t> parseErrors_;
};

int main()
{
    EventLoop loop;
    InetAddress addr(8081);
    HttpHealthServer server(&loop, addr, "HttpHealthServer");
    server.start();
    loop.loop();
    return 0;
}
