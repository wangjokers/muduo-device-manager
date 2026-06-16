#include "LengthHeaderCodec.h"

#include <arpa/inet.h>
#include <string.h>

#include "Buffer.h"
#include "TcpConnection.h"

LengthHeaderCodec::LengthHeaderCodec(
    const StringMessageCallback &messageCallback,
    const ErrorCallback &errorCallback,
    uint32_t maxBodyLength)
    : messageCallback_(messageCallback)
    , errorCallback_(errorCallback)
    , maxBodyLength_(maxBodyLength)
{
}

void LengthHeaderCodec::onMessage(
    const TcpConnectionPtr &conn, Buffer *buf, Timestamp receiveTime)
{
    // Buffer 会保留未消费字节，因此半包直接等待下一次可读事件即可。
    while (buf->readableBytes() >= kHeaderLength)
    {
        uint32_t networkLength = 0;
        ::memcpy(&networkLength, buf->peek(), kHeaderLength);
        const uint32_t bodyLength = ntohl(networkLength);

        if (bodyLength == 0 || bodyLength > maxBodyLength_)
        {
            buf->retrieveAll();
            if (errorCallback_)
            {
                errorCallback_(conn, bodyLength);
            }
            conn->shutdown();
            return;
        }

        const size_t frameLength = kHeaderLength + bodyLength;
        if (buf->readableBytes() < frameLength)
        {
            return;
        }

        buf->retrieve(kHeaderLength);
        const std::string message = buf->retrieveAsString(bodyLength);
        messageCallback_(conn, message, receiveTime);
        // 循环继续解析同一 Buffer 中可能粘连的下一帧。
    }
}

bool LengthHeaderCodec::send(
    const TcpConnectionPtr &conn, const std::string &message) const
{
    if (message.empty() || message.size() > maxBodyLength_)
    {
        return false;
    }

    const uint32_t networkLength = htonl(static_cast<uint32_t>(message.size()));
    std::string frame;
    frame.reserve(kHeaderLength + message.size());
    frame.append(reinterpret_cast<const char *>(&networkLength), kHeaderLength);
    frame.append(message);
    conn->send(frame);
    return true;
}
