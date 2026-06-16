#pragma once

#include <functional>
#include <stdint.h>
#include <string>

#include "Callbacks.h"
#include "noncopyable.h"

class Buffer;

// 处理 "4 字节网络序长度 + 消息体" 的消息边界，不关心消息体协议。
class LengthHeaderCodec : noncopyable
{
public:
    using StringMessageCallback = std::function<void(
        const TcpConnectionPtr &, const std::string &, Timestamp)>;
    using ErrorCallback = std::function<void(
        const TcpConnectionPtr &, uint32_t)>;

    explicit LengthHeaderCodec(
        const StringMessageCallback &messageCallback,
        const ErrorCallback &errorCallback = ErrorCallback(),
        uint32_t maxBodyLength = 1024 * 1024);

    void onMessage(const TcpConnectionPtr &conn, Buffer *buf, Timestamp receiveTime);
    bool send(const TcpConnectionPtr &conn, const std::string &message) const;

    uint32_t maxBodyLength() const { return maxBodyLength_; }

private:
    static const size_t kHeaderLength = sizeof(uint32_t);

    StringMessageCallback messageCallback_;
    ErrorCallback errorCallback_;
    uint32_t maxBodyLength_;
};
