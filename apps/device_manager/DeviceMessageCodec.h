#pragma once

#include <functional>
#include <stdint.h>
#include <string>
#include <vector>

#include "Callbacks.h"
#include "Timestamp.h"
#include "noncopyable.h"

class Buffer;

// DeviceMessageCodec 只负责解决 TCP "没有消息边界" 的问题。
//
// 一帧数据的格式为：
//   [4 字节 uint32_t 网络序 Body 长度][Body]
//
// 它不理解 device_id、register 等业务字段。这样以后把 Body 从 key=value
// 换成 JSON 时，只需要替换业务解析层，不需要重写 TCP 半包/粘包处理。
class DeviceMessageCodec : noncopyable
{
public:
    static const uint32_t kDefaultMaxBodyLength = 64 * 1024;

    using MessageCallback = std::function<void(
        const TcpConnectionPtr &, const std::string &, Timestamp)>;
    using ErrorCallback = std::function<void(
        const TcpConnectionPtr &, uint32_t)>;

    enum DecodeStatus
    {
        kDecodeOk,
        kInvalidLength
    };

    explicit DeviceMessageCodec(
        const MessageCallback &messageCallback,
        const ErrorCallback &errorCallback = ErrorCallback(),
        uint32_t maxBodyLength = kDefaultMaxBodyLength);

    void onMessage(const TcpConnectionPtr &conn, Buffer *buffer, Timestamp receiveTime);

    // 从 Buffer 中尽可能多地取出完整消息。
    //
    // 注意：返回 kDecodeOk 不等于一定解析出消息。收到半包时 messages 为空，
    // 数据仍留在 Buffer 中，等待下一次 TcpConnection 消息回调补齐。
    // decode 独立于真实连接，便于单元测试直接构造 Buffer。
    DecodeStatus decode(
        Buffer *buffer,
        std::vector<std::string> *messages,
        uint32_t *invalidLength) const;

    // encode 只组装内存中的完整帧，send 再把完整帧交给 TcpConnection。
    bool encode(const std::string &body, std::string *frame) const;
    bool send(const TcpConnectionPtr &conn, const std::string &body) const;

    uint32_t maxBodyLength() const { return maxBodyLength_; }

private:
    // uint32_t 固定占 4 字节，因此协议头长度也是 4 字节。
    static const size_t kHeaderLength = sizeof(uint32_t);

    MessageCallback messageCallback_;
    ErrorCallback errorCallback_;
    uint32_t maxBodyLength_;
};
