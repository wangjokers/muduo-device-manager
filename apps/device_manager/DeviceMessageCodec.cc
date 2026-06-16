#include "DeviceMessageCodec.h"

#include <arpa/inet.h>
#include <string.h>

#include "Buffer.h"
#include "TcpConnection.h"

DeviceMessageCodec::DeviceMessageCodec(
    const MessageCallback &messageCallback,
    const ErrorCallback &errorCallback,
    uint32_t maxBodyLength)
    : messageCallback_(messageCallback)
    , errorCallback_(errorCallback)
    , maxBodyLength_(maxBodyLength)
{
}

void DeviceMessageCodec::onMessage(
    const TcpConnectionPtr &conn, Buffer *buffer, Timestamp receiveTime)
{
    // 一次 socket 可读事件可能包含 0、1 或多条完整业务消息。
    // decode 先统一拆帧，再逐条调用上层业务回调。
    std::vector<std::string> messages;
    uint32_t invalidLength = 0;
    const DecodeStatus status = decode(buffer, &messages, &invalidLength);

    for (const std::string &message : messages)
    {
        messageCallback_(conn, message, receiveTime);
    }

    if (status == kInvalidLength)
    {
        // 非法长度意味着后续字节流已经不可信：记录错误并关闭该连接，
        // 但不会影响 DeviceServer 中的其他正常连接。
        if (errorCallback_)
        {
            errorCallback_(conn, invalidLength);
        }
        conn->forceClose();
    }
}

DeviceMessageCodec::DecodeStatus DeviceMessageCodec::decode(
    Buffer *buffer,
    std::vector<std::string> *messages,
    uint32_t *invalidLength) const
{
    // 至少有 4 字节时才有资格读取长度头。
    // 使用 while 而不是 if，是为了处理一次 read 收到多个完整帧的粘包情况。
    while (buffer->readableBytes() >= kHeaderLength)
    {
        uint32_t networkLength = 0;

        // peek() 只是查看可读区起点，不移动 readerIndex。
        // 不能直接把 char* 强转成 uint32_t* 解引用，否则可能遇到内存未对齐问题；
        // memcpy 到本地 uint32_t 更稳妥。
        ::memcpy(&networkLength, buffer->peek(), kHeaderLength);

        // TCP 协议字段统一使用网络字节序（大端）。ntohl 转为本机字节序，
        // 否则在小端机器上会把长度解释成完全不同的数字。
        const uint32_t bodyLength = ntohl(networkLength);

        if (bodyLength == 0 || bodyLength > maxBodyLength_)
        {
            if (invalidLength != nullptr)
            {
                *invalidLength = bodyLength;
            }
            buffer->retrieveAll();
            return kInvalidLength;
        }

        const size_t frameLength = kHeaderLength + bodyLength;
        if (buffer->readableBytes() < frameLength)
        {
            // 这是正常半包，不是错误。关键点是此处没有调用 retrieve，
            // 所以长度头和已有 Body 会继续保留在 Buffer，等待下次 read 补齐。
            return kDecodeOk;
        }

        // 到这里说明一个完整帧已经到齐：先消费 4 字节长度头，再消费 Body。
        buffer->retrieve(kHeaderLength);
        messages->push_back(buffer->retrieveAsString(bodyLength));

        // 不直接 return，继续回到 while 检查 Buffer 中是否还粘着下一帧。
    }

    return kDecodeOk;
}

bool DeviceMessageCodec::encode(const std::string &body, std::string *frame) const
{
    if (body.empty() || body.size() > maxBodyLength_ || frame == nullptr)
    {
        return false;
    }

    // htonl 与上面的 ntohl 相反：把本机 uint32_t 转为网络字节序。
    const uint32_t networkLength = htonl(static_cast<uint32_t>(body.size()));
    frame->clear();

    // reserve 只预留容量，不改变字符串长度，避免 append 时反复扩容。
    frame->reserve(kHeaderLength + body.size());

    // append 接收 char 字节序列，所以把 uint32_t 的地址看作 const char*。
    // 这里只是按原始 4 字节复制，不是在做字符串转换。
    frame->append(reinterpret_cast<const char *>(&networkLength), kHeaderLength);
    frame->append(body);
    return true;
}

bool DeviceMessageCodec::send(
    const TcpConnectionPtr &conn, const std::string &body) const
{
    std::string frame;
    if (!encode(body, &frame))
    {
        return false;
    }
    conn->send(frame);
    return true;
}
