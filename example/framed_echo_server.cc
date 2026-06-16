#include <atomic>
#include <string>

#include "InetAddress.h"
#include "LengthHeaderCodec.h"
#include "Logger.h"
#include "TcpConnection.h"
#include "TcpServer.h"

class FramedEchoServer
{
public:
    FramedEchoServer(EventLoop *loop, const InetAddress &addr, const std::string &name)
        : server_(loop, addr, name)
        , codec_(
              std::bind(&FramedEchoServer::onFrame, this, std::placeholders::_1,
                        std::placeholders::_2, std::placeholders::_3),
              std::bind(&FramedEchoServer::onParseError, this, std::placeholders::_1,
                        std::placeholders::_2))
        , activeConnections_(0)
        , totalConnections_(0)
        , receivedMessages_(0)
        , parseErrors_(0)
    {
        server_.setConnectionCallback(
            std::bind(&FramedEchoServer::onConnection, this, std::placeholders::_1));
        server_.setMessageCallback(
            std::bind(&LengthHeaderCodec::onMessage, &codec_, std::placeholders::_1,
                      std::placeholders::_2, std::placeholders::_3));
        server_.setThreadNum(3);
    }

    void start()
    {
        server_.start();
    }

private:
    void onConnection(const TcpConnectionPtr &conn)
    {
        if (conn->connected())
        {
            activeConnections_.fetch_add(1);
            totalConnections_.fetch_add(1);
            LOG_INFO("Framed connection UP : %s", conn->peerAddress().toIpPort().c_str());
        }
        else
        {
            const int64_t active = activeConnections_.fetch_sub(1) - 1;
            LOG_INFO(
                "Framed connection DOWN : %s, active=%lld, total=%llu, messages=%llu, parse_errors=%llu",
                conn->peerAddress().toIpPort().c_str(),
                static_cast<long long>(active),
                static_cast<unsigned long long>(totalConnections_.load()),
                static_cast<unsigned long long>(receivedMessages_.load()),
                static_cast<unsigned long long>(parseErrors_.load()));
        }
    }

    void onFrame(const TcpConnectionPtr &conn, const std::string &message, Timestamp)
    {
        receivedMessages_.fetch_add(1);
        codec_.send(conn, message);
    }

    void onParseError(const TcpConnectionPtr &conn, uint32_t bodyLength)
    {
        parseErrors_.fetch_add(1);
        LOG_ERROR("Invalid frame length %u from %s",
                  bodyLength, conn->peerAddress().toIpPort().c_str());
    }

    TcpServer server_;
    LengthHeaderCodec codec_;
    std::atomic<int64_t> activeConnections_;
    std::atomic<uint64_t> totalConnections_;
    std::atomic<uint64_t> receivedMessages_;
    std::atomic<uint64_t> parseErrors_;
};

int main()
{
    EventLoop loop;
    InetAddress addr(8082);
    FramedEchoServer server(&loop, addr, "FramedEchoServer");
    server.start();
    loop.loop();
    return 0;
}
