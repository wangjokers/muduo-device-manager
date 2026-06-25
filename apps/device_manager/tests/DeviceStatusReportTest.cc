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
#include <vector>

#include "DeviceProtocol.h"
#include "DeviceServer.h"
#include "DeviceSession.h"
#include "EventLoop.h"
#include "InetAddress.h"

namespace
{

const uint16_t kTestPort = 19334;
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
        const ssize_t n = ::send(fd, data + sent, length - sent, 0);
        if (n < 0 && errno == EINTR)
        {
            continue;
        }
        if (n <= 0)
        {
            return false;
        }
        sent += static_cast<size_t>(n);
    }
    return true;
}

bool receiveAll(int fd, char *data, size_t length)
{
    size_t received = 0;
    while (received < length)
    {
        const ssize_t n = ::recv(fd, data + received, length - received, 0);
        if (n < 0 && errno == EINTR)
        {
            continue;
        }
        if (n <= 0)
        {
            return false;
        }
        received += static_cast<size_t>(n);
    }
    return true;
}

bool sendFrame(int fd, const std::string &body)
{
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

    const uint32_t bodyLength = ntohl(networkLength);
    if (bodyLength == 0 || bodyLength > kMaxBodyLength)
    {
        return false;
    }

    body->assign(bodyLength, '\0');
    return receiveAll(fd, &(*body)[0], bodyLength);
}

int connectWithRetry()
{
    for (int attempt = 0; attempt < 50; ++attempt)
    {
        int fd = ::socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0)
        {
            return -1;
        }

        sockaddr_in address;
        ::memset(&address, 0, sizeof(address));
        address.sin_family = AF_INET;
        address.sin_port = htons(kTestPort);
        ::inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);

        if (::connect(fd, reinterpret_cast<sockaddr *>(&address),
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
    expect(parseDeviceBody(response, &fields, &error), "response parses");
    return fields;
}

DeviceFields registerDevice(int fd, const std::string &deviceId)
{
    RegisterRequest request;
    request.deviceId = deviceId;
    request.deviceType = "edge-sensor";
    request.softwareVersion = "1.0.0";
    return requestAndParse(fd, buildRegisterRequest(request));
}

StatusReportRequest makeStatus(const std::string &deviceId)
{
    StatusReportRequest status;
    status.deviceId = deviceId;
    status.cpuUsage = 12.5;
    status.memoryUsage = 45.0;
    status.diskUsage = 60.2;
    status.temperature = 48.6;
    status.uptimeSeconds = 3600;
    return status;
}

DeviceFields sendStatus(int fd, const StatusReportRequest &status)
{
    return requestAndParse(fd, buildStatusReportRequest(status));
}

void testStatusParsingAndSession()
{
    StatusReportRequest request = makeStatus("unit-device-001");
    DeviceFields fields;
    std::string error;
    expect(
        parseDeviceBody(buildStatusReportRequest(request), &fields, &error),
        "status body parses");

    StatusReportRequest parsed;
    expect(
        parseStatusReportRequest(fields, &parsed, &error),
        "status_report fields parse");
    expect(parsed.deviceId == "unit-device-001", "status device id parses");
    expect(parsed.cpuUsage == 12.5, "cpu usage parses");
    expect(parsed.uptimeSeconds == 3600, "uptime parses");

    DeviceSession session(TcpConnectionPtr(), Timestamp::now());
    const Timestamp reportedAt = Timestamp::now();
    session.updateStatus(parsed, reportedAt);
    const DeviceStatusSnapshot snapshot = session.latestStatus();
    expect(snapshot.valid, "session status becomes valid");
    expect(snapshot.cpuUsage == 12.5, "session stores cpu usage");
    expect(snapshot.memoryUsage == 45.0, "session stores memory usage");
    expect(snapshot.diskUsage == 60.2, "session stores disk usage");
    expect(snapshot.temperature == 48.6, "session stores temperature");
    expect(snapshot.uptimeSeconds == 3600, "session stores uptime");
    expect(snapshot.reportedAt == reportedAt, "session stores report time");
}

void testNormalStatusReport()
{
    int fd = connectWithRetry();
    expect(fd >= 0, "normal client connects");
    if (fd < 0)
    {
        return;
    }

    DeviceFields ack = registerDevice(fd, "status-normal-001");
    expect(ack["type"] == "register_ack", "normal register ack type");
    expect(ack["status"] == "ok", "normal register ack status");

    DeviceFields statusAck = sendStatus(fd, makeStatus("status-normal-001"));
    expect(statusAck["type"] == "status_ack", "normal status ack type");
    expect(statusAck["status"] == "ok", "normal status ack status");
    expect(
        statusAck["device_id"] == "status-normal-001",
        "normal status ack device id");
    ::close(fd);
}

void testUnregisteredStatusReport()
{
    int fd = connectWithRetry();
    expect(fd >= 0, "unregistered client connects");
    if (fd < 0)
    {
        return;
    }

    DeviceFields response = sendStatus(fd, makeStatus("status-unregistered-001"));
    expect(response["type"] == "error", "unregistered status returns error");
    expect(
        response["code"] == "unregistered_device",
        "unregistered status error code");
    ::close(fd);
}

void testMismatchedStatusReport()
{
    int fd = connectWithRetry();
    expect(fd >= 0, "mismatch client connects");
    if (fd < 0)
    {
        return;
    }

    DeviceFields ack = registerDevice(fd, "status-match-001");
    expect(ack["status"] == "ok", "mismatch register succeeds");

    DeviceFields response = sendStatus(fd, makeStatus("status-other-001"));
    expect(response["type"] == "error", "mismatch status returns error");
    expect(
        response["code"] == "status_device_mismatch",
        "mismatch status error code");
    ::close(fd);
}

void testInvalidNumericStatusReport()
{
    int fd = connectWithRetry();
    expect(fd >= 0, "invalid numeric client connects");
    if (fd < 0)
    {
        return;
    }

    DeviceFields ack = registerDevice(fd, "status-invalid-001");
    expect(ack["status"] == "ok", "invalid numeric register succeeds");

    const std::string body =
        "type=status_report\n"
        "device_id=status-invalid-001\n"
        "cpu_usage=bad\n"
        "memory_usage=45.0\n"
        "disk_usage=60.2\n"
        "temperature=48.6\n"
        "uptime_seconds=3600";
    DeviceFields response = requestAndParse(fd, body);
    expect(response["type"] == "error", "invalid numeric returns error");
    expect(
        response["code"] == "invalid_status_report",
        "invalid numeric error code");
    ::close(fd);
}

void concurrentStatusClient(int index)
{
    const std::string deviceId =
        "status-concurrent-" + std::to_string(index);
    int fd = connectWithRetry();
    expect(fd >= 0, "concurrent client connects");
    if (fd < 0)
    {
        return;
    }

    DeviceFields ack = registerDevice(fd, deviceId);
    expect(ack["status"] == "ok", "concurrent register succeeds");

    DeviceFields statusAck = sendStatus(fd, makeStatus(deviceId));
    expect(statusAck["type"] == "status_ack", "concurrent status ack type");
    expect(statusAck["status"] == "ok", "concurrent status ack status");
    ::close(fd);
}

void testConcurrentStatusReports()
{
    std::vector<std::thread> clients;
    for (int index = 0; index < 5; ++index)
    {
        clients.push_back(std::thread(concurrentStatusClient, index));
    }
    for (std::thread &client : clients)
    {
        client.join();
    }
}

void testRegistryCleanupAfterDisconnect()
{
    const std::string deviceId = "status-cleanup-001";
    int fd = connectWithRetry();
    expect(fd >= 0, "cleanup first client connects");
    if (fd < 0)
    {
        return;
    }

    DeviceFields firstAck = registerDevice(fd, deviceId);
    expect(firstAck["status"] == "ok", "cleanup first register succeeds");
    ::close(fd);

    std::this_thread::sleep_for(std::chrono::milliseconds(300));

    int secondFd = connectWithRetry();
    expect(secondFd >= 0, "cleanup second client connects");
    if (secondFd < 0)
    {
        return;
    }

    DeviceFields secondAck = registerDevice(secondFd, deviceId);
    expect(
        secondAck["status"] == "ok",
        "cleanup allows same device id after disconnect");
    ::close(secondFd);
}

void runClientScenarios(EventLoop *loop)
{
    testStatusParsingAndSession();
    testNormalStatusReport();
    testUnregisteredStatusReport();
    testMismatchedStatusReport();
    testInvalidNumericStatusReport();
    testConcurrentStatusReports();
    testRegistryCleanupAfterDisconnect();
    loop->quit();
}

} // namespace

int main()
{
    ::signal(SIGPIPE, SIG_IGN);

    EventLoop loop;
    InetAddress address(kTestPort, "127.0.0.1");
    DeviceServer server(&loop, address, 2, 0, 1);
    server.start();

    std::thread client(runClientScenarios, &loop);

    loop.runAfter(
        12.0,
        [&loop]() {
            expect(false, "status report integration test timed out");
            loop.quit();
        });

    loop.loop();
    client.join();

    if (failures.load() != 0)
    {
        std::cerr << failures.load()
                  << " status report test assertion(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "Device status report tests passed\n";
    return EXIT_SUCCESS;
}
