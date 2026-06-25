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
        << " [--hold-seconds 2]"
        << " [--heartbeat-count 0]"
        << " [--heartbeat-interval-ms 1000]"
        << " [--heartbeat-device-id device-001]"
        << " [--status-count 0]"
        << " [--status-interval-ms 1000]"
        << " [--cpu-usage 12.5]"
        << " [--memory-usage 45.0]"
        << " [--disk-usage 60.2]"
        << " [--temperature 48.6]"
        << " [--uptime-seconds 3600]"
        << " [--skip-register]\n";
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
    std::string heartbeatDeviceId;
    uint16_t port = 0;
    int holdSeconds = 2;
    int heartbeatCount = 0;
    int heartbeatIntervalMs = 1000;
    int statusCount = 0;
    int statusIntervalMs = 1000;
    double cpuUsage = 12.5;
    double memoryUsage = 45.0;
    double diskUsage = 60.2;
    double temperature = 48.6;
    uint64_t uptimeSeconds = 3600;
    bool skipRegister = false;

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
        else if (argument == "--heartbeat-count" &&
                 readValue(argc, argv, &i, &value))
        {
            heartbeatCount =
                static_cast<int>(::strtol(value.c_str(), nullptr, 10));
        }
        else if (argument == "--heartbeat-interval-ms" &&
                 readValue(argc, argv, &i, &value))
        {
            heartbeatIntervalMs =
                static_cast<int>(::strtol(value.c_str(), nullptr, 10));
        }
        else if (argument == "--heartbeat-device-id" &&
                 readValue(argc, argv, &i, &value))
        {
            heartbeatDeviceId = value;
        }
        else if (argument == "--status-count" &&
                 readValue(argc, argv, &i, &value))
        {
            statusCount =
                static_cast<int>(::strtol(value.c_str(), nullptr, 10));
        }
        else if (argument == "--status-interval-ms" &&
                 readValue(argc, argv, &i, &value))
        {
            statusIntervalMs =
                static_cast<int>(::strtol(value.c_str(), nullptr, 10));
        }
        else if (argument == "--cpu-usage" &&
                 readValue(argc, argv, &i, &value))
        {
            cpuUsage = ::strtod(value.c_str(), nullptr);
        }
        else if (argument == "--memory-usage" &&
                 readValue(argc, argv, &i, &value))
        {
            memoryUsage = ::strtod(value.c_str(), nullptr);
        }
        else if (argument == "--disk-usage" &&
                 readValue(argc, argv, &i, &value))
        {
            diskUsage = ::strtod(value.c_str(), nullptr);
        }
        else if (argument == "--temperature" &&
                 readValue(argc, argv, &i, &value))
        {
            temperature = ::strtod(value.c_str(), nullptr);
        }
        else if (argument == "--uptime-seconds" &&
                 readValue(argc, argv, &i, &value))
        {
            uptimeSeconds =
                static_cast<uint64_t>(::strtoull(value.c_str(), nullptr, 10));
        }
        else if (argument == "--skip-register")
        {
            skipRegister = true;
        }
        else
        {
            printUsage(argv[0]);
            return 2;
        }
    }

    if (host.empty() ||
        port == 0 ||
        deviceId.empty() ||
        holdSeconds < 0 ||
        heartbeatCount < 0 ||
        heartbeatIntervalMs < 0 ||
        statusCount < 0 ||
        statusIntervalMs < 0)
    {
        printUsage(argv[0]);
        return 2;
    }
    if (heartbeatDeviceId.empty())
    {
        heartbeatDeviceId = deviceId;
    }
    if (skipRegister && heartbeatCount == 0 && statusCount == 0)
    {
        heartbeatCount = 1;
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

    DeviceFields fields;
    std::string error;
    std::string response;
    if (!skipRegister)
    {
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

        if (!receiveFrame(socketFd, &response))
        {
            std::cerr << "receive register_ack failed\n";
            ::close(socketFd);
            return 1;
        }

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
    }
    else
    {
        fields["status"] = "ok";
    }

    if (fields["status"] == "ok")
    {
        HeartbeatRequest heartbeat;
        heartbeat.deviceId = heartbeatDeviceId;
        for (int index = 0; index < heartbeatCount; ++index)
        {
            if (!sendFrame(socketFd, buildHeartbeatRequest(heartbeat)))
            {
                std::cerr << "send heartbeat failed\n";
                ::close(socketFd);
                return 1;
            }

            std::string heartbeatResponse;
            if (!receiveFrame(socketFd, &heartbeatResponse))
            {
                std::cerr << "receive heartbeat_ack failed\n";
                ::close(socketFd);
                return 1;
            }

            DeviceFields heartbeatFields;
            if (!parseDeviceBody(heartbeatResponse, &heartbeatFields, &error))
            {
                std::cerr << "invalid heartbeat response: "
                          << heartbeatResponse << "\n";
                ::close(socketFd);
                return 1;
            }
            if (heartbeatFields["type"] == "error")
            {
                std::cout
                    << "heartbeat_error device_id=" << heartbeat.deviceId
                    << " code=" << heartbeatFields["code"]
                    << " message=" << heartbeatFields["message"]
                    << std::endl;
                ::close(socketFd);
                return 4;
            }
            if (heartbeatFields["type"] != "heartbeat_ack" ||
                heartbeatFields["status"] != "ok")
            {
                std::cerr << "invalid heartbeat response: "
                          << heartbeatResponse << "\n";
                ::close(socketFd);
                return 1;
            }

            std::cout
                << "heartbeat_ack device_id=" << heartbeat.deviceId
                << " status=" << heartbeatFields["status"]
                << " server_time=" << heartbeatFields["server_time"]
                << std::endl;

            if (index + 1 < heartbeatCount && heartbeatIntervalMs > 0)
            {
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(heartbeatIntervalMs));
            }
        }

        for (int index = 0; index < statusCount; ++index)
        {
            StatusReportRequest status;
            status.deviceId = deviceId;
            status.cpuUsage = cpuUsage;
            status.memoryUsage = memoryUsage;
            status.diskUsage = diskUsage;
            status.temperature = temperature;
            status.uptimeSeconds =
                uptimeSeconds +
                static_cast<uint64_t>(
                    index * (statusIntervalMs / 1000));

            if (!sendFrame(socketFd, buildStatusReportRequest(status)))
            {
                std::cerr << "send status_report failed\n";
                ::close(socketFd);
                return 1;
            }

            std::string statusResponse;
            if (!receiveFrame(socketFd, &statusResponse))
            {
                std::cerr << "receive status_ack failed\n";
                ::close(socketFd);
                return 1;
            }

            DeviceFields statusFields;
            if (!parseDeviceBody(statusResponse, &statusFields, &error))
            {
                std::cerr << "invalid status response: "
                          << statusResponse << "\n";
                ::close(socketFd);
                return 1;
            }
            if (statusFields["type"] == "error")
            {
                std::cout
                    << "status_error device_id=" << status.deviceId
                    << " code=" << statusFields["code"]
                    << " message=" << statusFields["message"]
                    << std::endl;
                ::close(socketFd);
                return 5;
            }
            if (statusFields["type"] != "status_ack" ||
                statusFields["status"] != "ok")
            {
                std::cerr << "invalid status response: "
                          << statusResponse << "\n";
                ::close(socketFd);
                return 1;
            }

            std::cout
                << "status_ack device_id=" << status.deviceId
                << " status=" << statusFields["status"]
                << " server_time=" << statusFields["server_time"]
                << std::endl;

            if (index + 1 < statusCount && statusIntervalMs > 0)
            {
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(statusIntervalMs));
            }
        }

        // 保持连接一段时间，让服务端在线设备表中能同时观察到多个 Agent。
        std::this_thread::sleep_for(std::chrono::seconds(holdSeconds));
    }
    ::close(socketFd);
    return fields["status"] == "ok" ? 0 : 3;
}
