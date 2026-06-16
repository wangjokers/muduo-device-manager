#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <chrono>
#include <iostream>
#include <string>
#include <thread>

#include "DeviceProtocol.h"

namespace
{

const uint32_t kMaxBodyLength = 64 * 1024;

void printUsage(const char *program)
{
    std::cerr
        << "Usage: " << program
        << " --host 127.0.0.1 --port 9000 --device-id device-001"
        << " [--device-type edge-sensor]"
        << " [--software-version 1.0.0]"
        << " [--hold-seconds 2]\n";
}

bool readValue(
    int argc,
    char *argv[],
    int *index,
    std::string *value)
{
    if (*index + 1 >= argc)
    {
        return false;
    }
    *value = argv[++(*index)];
    return true;
}

bool sendAll(int socketFd, const char *data, size_t length)
{
    // TCP send() 成功时也可能只发送一部分字节，返回值 count 才是本次
    // 真正发送的数量。因此必须循环，直到 length 个字节全部发送完。
    size_t sent = 0;
    while (sent < length)
    {
        const ssize_t count =
            ::send(socketFd, data + sent, length - sent, 0);
        if (count < 0 && errno == EINTR)
        {
            // EINTR 表示系统调用被信号打断，可以继续重试，不是连接错误。
            continue;
        }
        if (count <= 0)
        {
            return false;
        }
        sent += static_cast<size_t>(count);
    }
    return true;
}

bool receiveAll(int socketFd, char *data, size_t length)
{
    // TCP recv() 同样可能短读。这里需要精确读取固定长度的 header 或 Body，
    // 所以循环累加 received，不能假设一次 recv 就拿到全部数据。
    size_t received = 0;
    while (received < length)
    {
        const ssize_t count =
            ::recv(socketFd, data + received, length - received, 0);
        if (count < 0 && errno == EINTR)
        {
            continue;
        }
        if (count <= 0)
        {
            return false;
        }
        received += static_cast<size_t>(count);
    }
    return true;
}

bool sendFrame(int socketFd, const std::string &body)
{
    // 先发送 4 字节网络序长度，再发送 Body。sendAll 保证短写时继续发送。
    const uint32_t networkLength =
        htonl(static_cast<uint32_t>(body.size()));
    return sendAll(
               socketFd,
               reinterpret_cast<const char *>(&networkLength),
               sizeof(networkLength)) &&
           sendAll(socketFd, body.data(), body.size());
}

bool receiveFrame(int socketFd, std::string *body)
{
    uint32_t networkLength = 0;

    // 先精确读取 4 字节 header，解析出 Body 长度后再分配字符串空间。
    if (!receiveAll(
            socketFd,
            reinterpret_cast<char *>(&networkLength),
            sizeof(networkLength)))
    {
        return false;
    }

    const uint32_t bodyLength = ntohl(networkLength);
    if (bodyLength == 0 || bodyLength > kMaxBodyLength)
    {
        return false;
    }
    body->assign(bodyLength, '\0');

    // &(*body)[0] 取得字符串连续存储区的首地址，让 recv 直接写入。
    // 前面 assign 已保证字符串长度为 bodyLength，因此这块内存足够大。
    return receiveAll(socketFd, &(*body)[0], bodyLength);
}

} // namespace

int main(int argc, char *argv[])
{
    std::string host;
    std::string deviceId;
    std::string deviceType = "edge-sensor";
    std::string softwareVersion = "1.0.0";
    uint16_t port = 0;
    int holdSeconds = 2;

    for (int i = 1; i < argc; ++i)
    {
        std::string value;
        const std::string argument = argv[i];
        if (argument == "--host" && readValue(argc, argv, &i, &value))
        {
            host = value;
        }
        else if (argument == "--port" && readValue(argc, argv, &i, &value))
        {
            port = static_cast<uint16_t>(::strtoul(value.c_str(), nullptr, 10));
        }
        else if (argument == "--device-id" && readValue(argc, argv, &i, &value))
        {
            deviceId = value;
        }
        else if (argument == "--device-type" && readValue(argc, argv, &i, &value))
        {
            deviceType = value;
        }
        else if (argument == "--software-version" &&
                 readValue(argc, argv, &i, &value))
        {
            softwareVersion = value;
        }
        else if (argument == "--hold-seconds" &&
                 readValue(argc, argv, &i, &value))
        {
            holdSeconds = static_cast<int>(::strtol(value.c_str(), nullptr, 10));
        }
        else
        {
            printUsage(argv[0]);
            return 2;
        }
    }

    if (host.empty() || port == 0 || deviceId.empty() || holdSeconds < 0)
    {
        printUsage(argv[0]);
        return 2;
    }

    // 对端关闭后继续 send 可能触发 SIGPIPE，默认行为会终止进程。
    // 测试 Agent 忽略该信号，改由 send 的返回值处理错误。
    ::signal(SIGPIPE, SIG_IGN);
    const int socketFd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (socketFd < 0)
    {
        std::cerr << "socket failed: " << ::strerror(errno) << "\n";
        return 1;
    }

    sockaddr_in address;
    // sockaddr_in 是 C 结构体，先清零，避免未初始化字段带入系统调用。
    ::memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    if (::inet_pton(AF_INET, host.c_str(), &address.sin_addr) != 1)
    {
        std::cerr << "invalid IPv4 address: " << host << "\n";
        ::close(socketFd);
        return 1;
    }

    if (::connect(
            socketFd,
            reinterpret_cast<sockaddr *>(&address),
            sizeof(address)) < 0)
    {
        std::cerr << "connect failed: " << ::strerror(errno) << "\n";
        ::close(socketFd);
        return 1;
    }

    RegisterRequest request;
    request.deviceId = deviceId;
    request.deviceType = deviceType;
    request.softwareVersion = softwareVersion;

    // DeviceProtocol 生成业务 Body，sendFrame 再添加长度头。
    if (!sendFrame(socketFd, buildRegisterRequest(request)))
    {
        std::cerr << "send register failed\n";
        ::close(socketFd);
        return 1;
    }

    std::string response;
    if (!receiveFrame(socketFd, &response))
    {
        std::cerr << "receive register_ack failed\n";
        ::close(socketFd);
        return 1;
    }

    DeviceFields fields;
    std::string error;
    if (!parseDeviceBody(response, &fields, &error) ||
        fields["type"] != "register_ack")
    {
        std::cerr << "invalid response: " << response << "\n";
        ::close(socketFd);
        return 1;
    }

    std::cout
        << "register_ack device_id=" << deviceId
        << " status=" << fields["status"]
        << " online_devices=" << fields["online_devices"];
    if (fields.find("reason") != fields.end())
    {
        std::cout << " reason=" << fields["reason"];
    }
    std::cout << std::endl;

    if (fields["status"] == "ok")
    {
        // 保持连接一段时间，让服务端在线设备表中能同时观察到多个 Agent。
        std::this_thread::sleep_for(std::chrono::seconds(holdSeconds));
    }
    ::close(socketFd);
    return fields["status"] == "ok" ? 0 : 3;
}
