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

#include "ConfigSnapshotAdapter.h"
#include "ConfigSnapshotProtocol.h"
#include "DeviceProtocol.h"
#include "NetworkStatus.h"
#include "SystemStatus.h"

namespace
{

const uint32_t kMaxBodyLength = 64 * 1024;
volatile sig_atomic_t g_running = 1;

struct AgentOptions
{
    std::string host;
    std::string deviceId;
    std::string deviceType;
    std::string softwareVersion;
    uint16_t port;
    int heartbeatIntervalMs;
    int statusIntervalMs;
    int configIntervalMs;
    int reconnectIntervalMs;

    AgentOptions()
        : deviceType("raspberry-pi")
        , softwareVersion("1.0.0")
        , port(0)
        , heartbeatIntervalMs(5000)
        , statusIntervalMs(5000)
        , configIntervalMs(30000)
        , reconnectIntervalMs(3000)
    {
    }
};

void handleSignal(int)
{
    g_running = 0;
}

void printUsage(const char *program)
{
    std::cerr
        << "Usage: " << program
        << " --host 127.0.0.1 --port 9000 --device-id raspi-001"
        << " [--device-type raspberry-pi]"
        << " [--software-version 1.0.0]"
        << " [--heartbeat-interval-ms 5000]"
        << " [--status-interval-ms 5000]"
        << " [--config-interval-ms 30000]"
        << " [--reconnect-interval-ms 3000]\n";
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

bool parseOptions(int argc, char *argv[], AgentOptions *options)
{
    for (int i = 1; i < argc; ++i)
    {
        std::string value;
        const std::string argument = argv[i];
        if (argument == "--host" && readValue(argc, argv, &i, &value))
        {
            options->host = value;
        }
        else if (argument == "--port" && readValue(argc, argv, &i, &value))
        {
            options->port =
                static_cast<uint16_t>(::strtoul(value.c_str(), nullptr, 10));
        }
        else if (argument == "--device-id" &&
                 readValue(argc, argv, &i, &value))
        {
            options->deviceId = value;
        }
        else if (argument == "--device-type" &&
                 readValue(argc, argv, &i, &value))
        {
            options->deviceType = value;
        }
        else if (argument == "--software-version" &&
                 readValue(argc, argv, &i, &value))
        {
            options->softwareVersion = value;
        }
        else if (argument == "--heartbeat-interval-ms" &&
                 readValue(argc, argv, &i, &value))
        {
            options->heartbeatIntervalMs =
                static_cast<int>(::strtol(value.c_str(), nullptr, 10));
        }
        else if (argument == "--status-interval-ms" &&
                 readValue(argc, argv, &i, &value))
        {
            options->statusIntervalMs =
                static_cast<int>(::strtol(value.c_str(), nullptr, 10));
        }
        else if (argument == "--config-interval-ms" &&
                 readValue(argc, argv, &i, &value))
        {
            options->configIntervalMs =
                static_cast<int>(::strtol(value.c_str(), nullptr, 10));
        }
        else if (argument == "--reconnect-interval-ms" &&
                 readValue(argc, argv, &i, &value))
        {
            options->reconnectIntervalMs =
                static_cast<int>(::strtol(value.c_str(), nullptr, 10));
        }
        else
        {
            return false;
        }
    }

    return !options->host.empty() &&
           options->port != 0 &&
           !options->deviceId.empty() &&
           options->heartbeatIntervalMs > 0 &&
           options->statusIntervalMs > 0 &&
           options->configIntervalMs > 0 &&
           options->reconnectIntervalMs > 0;
}

bool sendAll(int socketFd, const char *data, size_t length)
{
    size_t sent = 0;
    while (sent < length)
    {
        const ssize_t count =
            ::send(socketFd, data + sent, length - sent, 0);
        if (count < 0 && errno == EINTR)
        {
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
    return receiveAll(socketFd, &(*body)[0], bodyLength);
}

int connectToServer(const AgentOptions &options)
{
    const int socketFd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (socketFd < 0)
    {
        std::cerr << "agent socket_failed error=" << ::strerror(errno) << "\n";
        return -1;
    }

    sockaddr_in address;
    ::memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(options.port);
    if (::inet_pton(AF_INET, options.host.c_str(), &address.sin_addr) != 1)
    {
        std::cerr << "agent invalid_host host=" << options.host << "\n";
        ::close(socketFd);
        return -1;
    }

    if (::connect(
            socketFd,
            reinterpret_cast<sockaddr *>(&address),
            sizeof(address)) != 0)
    {
        std::cerr << "agent connect_failed host=" << options.host
                  << " port=" << options.port
                  << " error=" << ::strerror(errno) << "\n";
        ::close(socketFd);
        return -1;
    }

    std::cout << "agent connected host=" << options.host
              << " port=" << options.port << "\n";
    return socketFd;
}

bool requestAndParse(
    int socketFd,
    const std::string &body,
    DeviceFields *fields)
{
    std::string response;
    std::string error;
    return sendFrame(socketFd, body) &&
           receiveFrame(socketFd, &response) &&
           parseDeviceBody(response, fields, &error);
}

bool registerDevice(int socketFd, const AgentOptions &options)
{
    RegisterRequest request;
    request.deviceId = options.deviceId;
    request.deviceType = options.deviceType;
    request.softwareVersion = options.softwareVersion;

    DeviceFields fields;
    if (!requestAndParse(socketFd, buildRegisterRequest(request), &fields))
    {
        std::cerr << "agent register_failed reason=no_response\n";
        return false;
    }

    if (fields["type"] != "register_ack" || fields["status"] != "ok")
    {
        std::cerr << "agent register_rejected status=" << fields["status"];
        if (fields.find("reason") != fields.end())
        {
            std::cerr << " reason=" << fields["reason"];
        }
        std::cerr << "\n";
        return false;
    }

    std::cout << "agent register_ok device_id=" << options.deviceId
              << " online_devices=" << fields["online_devices"] << "\n";
    return true;
}

bool sendHeartbeat(int socketFd, const AgentOptions &options)
{
    HeartbeatRequest request;
    request.deviceId = options.deviceId;

    DeviceFields fields;
    if (!requestAndParse(socketFd, buildHeartbeatRequest(request), &fields))
    {
        std::cerr << "agent heartbeat_failed reason=no_response\n";
        return false;
    }

    if (fields["type"] != "heartbeat_ack" || fields["status"] != "ok")
    {
        std::cerr << "agent heartbeat_rejected type=" << fields["type"];
        if (fields.find("code") != fields.end())
        {
            std::cerr << " code=" << fields["code"];
        }
        std::cerr << "\n";
        return false;
    }

    std::cout << "agent heartbeat_ok device_id=" << options.deviceId
              << " server_time=" << fields["server_time"] << "\n";
    return true;
}

bool sendStatusReport(
    int socketFd,
    const AgentOptions &options,
    CpuSample *previousCpu)
{
    const SystemStatus status = collectSystemStatus(*previousCpu);
    readCpuSample(previousCpu);

    DeviceFields fields;
    if (!requestAndParse(
            socketFd,
            buildStatusReportRequest(
                buildStatusReport(options.deviceId, status)),
            &fields))
    {
        std::cerr << "agent status_failed reason=no_response\n";
        return false;
    }

    if (fields["type"] != "status_ack" || fields["status"] != "ok")
    {
        std::cerr << "agent status_rejected type=" << fields["type"];
        if (fields.find("code") != fields.end())
        {
            std::cerr << " code=" << fields["code"];
        }
        std::cerr << "\n";
        return false;
    }

    std::cout << "agent status_ok device_id=" << options.deviceId
              << " cpu=" << status.cpuUsage
              << " memory=" << status.memoryUsage
              << " disk=" << status.diskUsage
              << " temperature=" << status.temperature
              << " uptime_seconds=" << status.uptimeSeconds
              << " server_time=" << fields["server_time"] << "\n";
    return true;
}

bool sendConfigSnapshot(int socketFd, const AgentOptions &options)
{
    const NetworkStatus networkStatus = collectNetworkStatus();//1.采集树莓派当前的网络状态，保存在network status这个对象里面。
        //2.把采集到的数据转换成上报快照
    ConfigSnapshotRequest snapshot; //保存配置快照
    std::string error;              //保存错误信息
    if (!convertNetworkStatusToConfigSnapshot(
            options.deviceId,
            networkStatus,
            &snapshot,
            &error))
    {
        std::cerr << "agent config_snapshot_failed stage=convert reason="
                  << error << "\n";
        return false;
    }
    //3.把配置快照对象转换成上报请求的body字符串
    std::string body;
    if (!buildConfigSnapshotRequest(snapshot, &body, &error))
    {
        std::cerr << "agent config_snapshot_failed stage=encode reason="
                  << error << "\n";
        return false;
    }
    /*4.发送信息，并解析服务端回复把body作为请求发送出去，并把收到的内容解析到fields中*/
    DeviceFields fields;
    if (!requestAndParse(socketFd, body, &fields))
    {
        std::cerr << "agent config_snapshot_failed stage=transport "
                  << "reason=no_response\n";
        return false;
    }
    /*5.确认服务端是否接受了这次快照的上报*/
    if (fields["type"] != "config_snapshot_ack" ||
        fields["status"] != "ok" ||
        fields["device_id"] != options.deviceId)
    {
        std::cerr << "agent config_snapshot_rejected type=" << fields["type"]
                  << " status=" << fields["status"];
        if (fields.find("code") != fields.end())
        {
            std::cerr << " code=" << fields["code"];
        }
        std::cerr << "\n";
        return false;
    }
    /*6打印成功后的信息*/
    std::cout << "agent config_snapshot_ok device_id=" << options.deviceId
              << " hostname=" << snapshot.hostname
              << " default_route_dev="
              << (snapshot.defaultRouteDev.empty()
                      ? "none"
                      : snapshot.defaultRouteDev)
              << " dns=" << snapshot.dnsServers.size()
              << " interfaces=" << snapshot.interfaces.size()
              << " neighbors=" << snapshot.neighbors.size()
              << " collected_at_epoch_seconds="
              << snapshot.collectedAtEpochSeconds
              << " server_time=" << fields["server_time"] << "\n";
    return true;
}

void runSession(int socketFd, const AgentOptions &options)
{
    if (!registerDevice(socketFd, options))
    {
        return;
    }

    CpuSample previousCpu;
    readCpuSample(&previousCpu);

    typedef std::chrono::steady_clock Clock;
    Clock::time_point nextHeartbeat = Clock::now();
    Clock::time_point nextStatus = Clock::now();
    Clock::time_point nextConfig = Clock::now();

    while (g_running)
    {
        const Clock::time_point now = Clock::now();
        if (now >= nextHeartbeat)
        {
            if (!sendHeartbeat(socketFd, options))
            {
                return;
            }
            nextHeartbeat =
                now + std::chrono::milliseconds(options.heartbeatIntervalMs);
        }

        if (now >= nextStatus)
        {
            if (!sendStatusReport(socketFd, options, &previousCpu))
            {
                return;
            }
            nextStatus =
                now + std::chrono::milliseconds(options.statusIntervalMs);
        }

        if (now >= nextConfig)
        {
            if (!sendConfigSnapshot(socketFd, options))
            {
                return;
            }
            nextConfig =
                now + std::chrono::milliseconds(options.configIntervalMs);
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}

} // namespace

int main(int argc, char *argv[])
{
    AgentOptions options;
    if (!parseOptions(argc, argv, &options))
    {
        printUsage(argv[0]);
        return 2;
    }

    ::signal(SIGINT, handleSignal);
    ::signal(SIGTERM, handleSignal);
    ::signal(SIGPIPE, SIG_IGN);

    std::cout << "agent starting device_id=" << options.deviceId
              << " device_type=" << options.deviceType
              << " server=" << options.host << ":" << options.port << "\n";

    while (g_running)
    {
        const int socketFd = connectToServer(options);
        if (socketFd >= 0)
        {
            runSession(socketFd, options);
            ::close(socketFd);
            std::cout << "agent disconnected device_id="
                      << options.deviceId << "\n";
        }

        if (g_running)
        {
            std::this_thread::sleep_for(
                std::chrono::milliseconds(options.reconnectIntervalMs));
        }
    }

    std::cout << "agent stopped device_id=" << options.deviceId << "\n";
    return 0;
}
