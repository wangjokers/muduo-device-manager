#include <arpa/inet.h>

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#include "Buffer.h"
#include "DeviceMessageCodec.h"

namespace
{

int failures = 0;

void expect(bool condition, const std::string &message)
{
    if (!condition)
    {
        ++failures;
        std::cerr << "FAIL: " << message << "\n";
    }
}

std::string frameFor(
    const DeviceMessageCodec &codec,
    const std::string &body)
{
    std::string frame;
    expect(codec.encode(body, &frame), "encode should succeed");
    return frame;
}

void appendLength(Buffer *buffer, uint32_t bodyLength)
{
    const uint32_t networkLength = htonl(bodyLength);
    buffer->append(
        reinterpret_cast<const char *>(&networkLength),
        sizeof(networkLength));
}

void testCompleteFrame(const DeviceMessageCodec &codec)
{
    Buffer buffer;
    const std::string frame = frameFor(codec, "one");
    buffer.append(frame.data(), frame.size());
    std::vector<std::string> messages;
    uint32_t invalidLength = 0;

    expect(
        codec.decode(&buffer, &messages, &invalidLength) ==
            DeviceMessageCodec::kDecodeOk,
        "complete frame status");
    expect(messages.size() == 1 && messages[0] == "one", "complete frame body");
    expect(buffer.readableBytes() == 0, "complete frame consumes buffer");
}

void testPartialFrame(const DeviceMessageCodec &codec)
{
    Buffer buffer;
    const std::string frame = frameFor(codec, "partial");

    // 第一次只放入长度头的前 2 字节，模拟 TCP 把 header 拆开。
    buffer.append(frame.data(), 2);
    std::vector<std::string> messages;
    uint32_t invalidLength = 0;

    codec.decode(&buffer, &messages, &invalidLength);
    expect(messages.empty(), "partial header emits no message");
    expect(buffer.readableBytes() == 2, "partial header remains buffered");

    // 第二次再放 4 字节：此时 header 已完整，但 Body 仍然不完整。
    buffer.append(frame.data() + 2, 4);
    codec.decode(&buffer, &messages, &invalidLength);
    expect(messages.empty(), "partial body emits no message");
    expect(buffer.readableBytes() == 6, "partial body remains buffered");

    // 第三次补齐剩余 Body，此时才应该产出一条完整消息。
    buffer.append(frame.data() + 6, frame.size() - 6);
    codec.decode(&buffer, &messages, &invalidLength);
    expect(messages.size() == 1 && messages[0] == "partial", "partial frame completes");
    expect(buffer.readableBytes() == 0, "completed partial frame consumes buffer");
}

void testStickyFrames(const DeviceMessageCodec &codec)
{
    Buffer buffer;
    const std::string first = frameFor(codec, "first");
    const std::string second = frameFor(codec, "second");
    const std::string trailing = frameFor(codec, "trailing");
    // 一次 append 放入两个完整帧，再附带下一帧的 3 字节残片：
    // 验证 Codec 能解析前两帧，同时保留最后的半包。
    buffer.append((first + second + trailing.substr(0, 3)).data(),
                  first.size() + second.size() + 3);
    std::vector<std::string> messages;
    uint32_t invalidLength = 0;

    codec.decode(&buffer, &messages, &invalidLength);
    expect(
        messages.size() == 2 &&
            messages[0] == "first" &&
            messages[1] == "second",
        "sticky frames decode independently");
    expect(buffer.readableBytes() == 3, "trailing partial header remains");
}

void testInvalidLengths(const DeviceMessageCodec &codec)
{
    Buffer zero;
    appendLength(&zero, 0);
    zero.append("junk", 4);
    std::vector<std::string> messages;
    uint32_t invalidLength = 99;
    expect(
        codec.decode(&zero, &messages, &invalidLength) ==
            DeviceMessageCodec::kInvalidLength,
        "zero length is invalid");
    expect(invalidLength == 0, "zero length is reported");
    expect(zero.readableBytes() == 0, "invalid frame clears buffer");

    Buffer oversized;
    appendLength(&oversized, codec.maxBodyLength() + 1);
    expect(
        codec.decode(&oversized, &messages, &invalidLength) ==
            DeviceMessageCodec::kInvalidLength,
        "oversized length is invalid");
    expect(
        invalidLength == codec.maxBodyLength() + 1,
        "oversized length is reported");
    expect(oversized.readableBytes() == 0, "oversized frame clears buffer");
}

void testEncodeLimits(const DeviceMessageCodec &codec)
{
    std::string frame;
    expect(!codec.encode("", &frame), "empty body is rejected");
    expect(
        !codec.encode(
            std::string(codec.maxBodyLength() + 1, 'x'),
            &frame),
        "oversized body is rejected");
    expect(
        codec.encode(
            std::string(codec.maxBodyLength(), 'x'),
            &frame),
        "maximum body length is accepted");
}

} // namespace

int main()
{
    DeviceMessageCodec codec(
        [](const TcpConnectionPtr &, const std::string &, Timestamp) {});

    testCompleteFrame(codec);
    testPartialFrame(codec);
    testStickyFrames(codec);
    testInvalidLengths(codec);
    testEncodeLimits(codec);

    if (failures != 0)
    {
        std::cerr << failures << " codec test assertion(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "DeviceMessageCodec tests passed: 6 scenarios\n";
    return EXIT_SUCCESS;
}
