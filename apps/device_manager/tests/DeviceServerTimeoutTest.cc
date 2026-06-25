#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>

#include "DeviceProtocol.h"
#include "DeviceServer.h"
#include "EventLoop.h"
#include "InetAddress.h"

namespace
{

const uint16_t kTestPort = 19333;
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

void runClient(EventLoop *loop)
{
    int fd = connectWithRetry();
    expect(fd >= 0, "client connects to device server");
    if (fd < 0)
    {
        loop->quit();
        return;
    }

    RegisterRequest request;
    request.deviceId = "timeout-device-001";
    request.deviceType = "edge-sensor";
    request.softwareVersion = "1.0.0";

    expect(sendFrame(fd, buildRegisterRequest(request)), "client sends register");

    std::string response;
    expect(receiveFrame(fd, &response), "client receives register ack");

    DeviceFields fields;
    std::string error;
    expect(parseDeviceBody(response, &fields, &error), "register ack parses");
    expect(fields["type"] == "register_ack", "register ack type");
    expect(fields["status"] == "ok", "register ack status");

    std::this_thread::sleep_for(std::chrono::seconds(3));

    char byte = 0;
    const ssize_t n = ::recv(fd, &byte, sizeof(byte), 0);
    expect(
        n == 0 || (n < 0 && (errno == ECONNRESET || errno == EPIPE)),
        "server closes idle registered device");

    ::close(fd);
    loop->quit();
}

} // namespace

int main()
{
    EventLoop loop;
    InetAddress address(kTestPort, "127.0.0.1");
    DeviceServer server(&loop, address, 0, 1, 1);
    server.start();

    std::thread client(runClient, &loop);

    loop.runAfter(
        6.0,
        [&loop]() {
            expect(false, "device timeout integration test timed out");
            loop.quit();
        });

    loop.loop();
    client.join();

    if (failures.load() != 0)
    {
        std::cerr << failures.load()
                  << " device timeout test assertion(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "DeviceServer timeout test passed\n";
    return EXIT_SUCCESS;
}
