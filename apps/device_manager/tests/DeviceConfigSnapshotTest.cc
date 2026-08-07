#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>

#include "ConfigSnapshotProtocol.h"
#include "DeviceProtocol.h"
#include "DeviceServer.h"
#include "DeviceSession.h"
#include "EventLoop.h"
#include "InetAddress.h"

namespace
{

const uint16_t kTestPort = 19335;
const uint32_t kMaxBodyLength = 64 * 1024;
std::atomic<int> failures(0);

void expect(bool condition, const std::string &message)
{
    if (!condition)
    {
        ++failures;
        std::cerr << "FAIL: " << message << "\n";
    }
}

bool sendAll(int fd, const char *data, size_t length)
{
    size_t sent = 0;
    while (sent < length)
    {
        const ssize_t count = ::send(fd, data + sent, length - sent, 0);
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

bool receiveAll(int fd, char *data, size_t length)
{
    size_t received = 0;
    while (received < length)
    {
        const ssize_t count = ::recv(fd, data + received, length - received, 0);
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

bool sendFrame(int fd, const std::string &body)
{
    if (body.empty() || body.size() > kMaxBodyLength)
    {
        return false;
    }
    const uint32_t networkLength =
        htonl(static_cast<uint32_t>(body.size()));
    return sendAll(
               fd,
               reinterpret_cast<const char *>(&networkLength),
               sizeof(networkLength)) &&
           sendAll(fd, body.data(), body.size());
}

bool receiveFrame(int fd, std::string *body)
{
    uint32_t networkLength = 0;
    if (!receiveAll(
            fd,
            reinterpret_cast<char *>(&networkLength),
            sizeof(networkLength)))
    {
        return false;
    }
    const uint32_t length = ntohl(networkLength);
    if (length == 0 || length > kMaxBodyLength)
    {
        return false;
    }
    body->assign(length, '\0');
    return receiveAll(fd, &(*body)[0], length);
}

int connectWithRetry()
{
    for (int attempt = 0; attempt < 50; ++attempt)
    {
        const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0)
        {
            return -1;
        }

        sockaddr_in address;
        ::memset(&address, 0, sizeof(address));
        address.sin_family = AF_INET;
        address.sin_port = htons(kTestPort);
        ::inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
        if (::connect(
                fd,
                reinterpret_cast<sockaddr *>(&address),
                sizeof(address)) == 0)
        {
            return fd;
        }
        ::close(fd);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return -1;
}

DeviceFields requestAndParse(int fd, const std::string &body)
{
    expect(sendFrame(fd, body), "client sends frame");
    std::string response;
    expect(receiveFrame(fd, &response), "client receives response frame");
    DeviceFields fields;
    std::string error;
    expect(parseDeviceBody(response, &fields, &error), "response body parses");
    return fields;
}

DeviceFields registerDevice(int fd, const std::string &deviceId)
{
    RegisterRequest request;
    request.deviceId = deviceId;
    request.deviceType = "raspberry-pi";
    request.softwareVersion = "1.0.0";
    return requestAndParse(fd, buildRegisterRequest(request));
}

ConfigSnapshotRequest makeSnapshot(const std::string &deviceId)
{
    ConfigSnapshotRequest request;
    request.deviceId = deviceId;
    request.hostname = "raspberrypi";
    request.collectedAtEpochSeconds = 1785945600;
    request.defaultRouteDev = "eth0";
    request.defaultRouteVia = "192.168.1.1";
    request.dnsServers.push_back("192.168.1.1");

    NetworkInterfaceSnapshot interface;
    interface.name = "eth0";
    interface.up = true;
    interface.ipv4 = "192.168.1.20";
    request.interfaces.push_back(interface);

    NetworkNeighborSnapshot neighbor;
    neighbor.ipAddress = "192.168.1.1";
    neighbor.macAddress = "02:00:00:00:00:01";
    neighbor.interfaceName = "eth0";
    neighbor.state = "complete";
    request.neighbors.push_back(neighbor);
    return request;
}

std::string encodeSnapshot(const ConfigSnapshotRequest &request)
{
    std::string body;
    std::string error;
    expect(
        buildConfigSnapshotRequest(request, &body, &error),
        "config snapshot request encodes");
    return body;
}

void testSessionStoresLatestSnapshot()
{
    DeviceSession session(TcpConnectionPtr(), Timestamp::now());
    ConfigSnapshotRequest first = makeSnapshot("session-device");
    const Timestamp firstReceivedAt = Timestamp::now();
    session.updateConfigSnapshot(first, firstReceivedAt);

    DeviceConfigSnapshotState state = session.latestConfigSnapshot();
    expect(state.valid, "session config snapshot becomes valid");
    expect(
        state.snapshot.defaultRouteVia == "192.168.1.1",
        "session stores first route gateway");
    expect(
        state.receivedAt == firstReceivedAt,
        "session stores server receive time");
    expect(
        session.lastSeen() == firstReceivedAt,
        "config snapshot refreshes lastSeen");

    ConfigSnapshotRequest second = first;
    second.defaultRouteVia = "192.168.1.254";
    second.collectedAtEpochSeconds += 10;
    const Timestamp secondReceivedAt = Timestamp::now();
    session.updateConfigSnapshot(second, secondReceivedAt);

    state = session.latestConfigSnapshot();
    expect(
        state.snapshot.defaultRouteVia == "192.168.1.254",
        "second snapshot replaces first snapshot");
    expect(
        state.snapshot.collectedAtEpochSeconds ==
            second.collectedAtEpochSeconds,
        "second collection timestamp is stored");
}

void testUnregisteredSnapshot()
{
    const int fd = connectWithRetry();
    expect(fd >= 0, "unregistered client connects");
    if (fd < 0)
    {
        return;
    }
    const DeviceFields response = requestAndParse(
        fd,
        encodeSnapshot(makeSnapshot("config-unregistered")));
    expect(response.find("type") != response.end() &&
               response.find("code") != response.end(),
           "unregistered response has required fields");
    expect(response.at("type") == "error", "unregistered returns error");
    expect(
        response.at("code") == "unregistered_device",
        "unregistered error code");
    ::close(fd);
}

void testNormalAndMismatchedSnapshot()
{
    const int fd = connectWithRetry();
    expect(fd >= 0, "normal client connects");
    if (fd < 0)
    {
        return;
    }

    DeviceFields response = registerDevice(fd, "config-normal");
    expect(response["status"] == "ok", "normal device registers");

    response = requestAndParse(
        fd,
        encodeSnapshot(makeSnapshot("config-normal")));
    expect(
        response["type"] == "config_snapshot_ack",
        "valid snapshot returns config ack");
    expect(response["status"] == "ok", "config ack status is ok");
    expect(
        response["device_id"] == "config-normal",
        "config ack device id matches");

    response = requestAndParse(
        fd,
        encodeSnapshot(makeSnapshot("different-device")));
    expect(response["type"] == "error", "mismatch returns error");
    expect(
        response["code"] == "config_snapshot_device_mismatch",
        "mismatch error code");
    ::close(fd);
}

void testInvalidSnapshot()
{
    const int fd = connectWithRetry();
    expect(fd >= 0, "invalid snapshot client connects");
    if (fd < 0)
    {
        return;
    }
    DeviceFields response = registerDevice(fd, "config-invalid");
    expect(response["status"] == "ok", "invalid snapshot device registers");

    const std::string invalidBody =
        "type=config_snapshot\n"
        "device_id=config-invalid\n"
        "hostname=raspberrypi\n"
        "collected_at_epoch_seconds=1785945600\n"
        "dns_count=1\n"
        "dns_0=not-an-ip\n"
        "interface_count=0\n"
        "neighbor_count=0";
    response = requestAndParse(fd, invalidBody);
    expect(response["type"] == "error", "invalid snapshot returns error");
    expect(
        response["code"] == "invalid_config_snapshot",
        "invalid snapshot error code");
    ::close(fd);
}

void runClientScenarios(EventLoop *loop)
{
    testSessionStoresLatestSnapshot();
    testUnregisteredSnapshot();
    testNormalAndMismatchedSnapshot();
    testInvalidSnapshot();

    // 最后一个客户端 close 后，连接所属 subLoop 还要把 removeConnection
    // 投递回 mainLoop。给这条异步清理链路留出时间，避免测试先销毁
    // DeviceServer，随后才执行绑定了 server this 指针的回调。
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    loop->quit();
}

} // namespace

int main()
{
    ::signal(SIGPIPE, SIG_IGN);
    EventLoop loop;
    InetAddress address(kTestPort, "127.0.0.1");
    DeviceServer server(&loop, address, 2);
    server.start();

    std::thread client(runClientScenarios, &loop);
    loop.runAfter(
        10.0,
        [&loop]() {
            expect(false, "device config snapshot test timed out");
            loop.quit();
        });
    loop.loop();
    client.join();

    if (failures.load() != 0)
    {
        std::cerr << failures.load()
                  << " device config snapshot assertion(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "Device config snapshot tests passed\n";
    return EXIT_SUCCESS;
}
