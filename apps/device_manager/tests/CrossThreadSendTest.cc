#include <fcntl.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <chrono>
#include <cerrno>
#include <condition_variable>
#include <cstdlib>
#include <functional>
#include <future>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "Buffer.h"
#include "EventLoop.h"
#include "EventLoopThread.h"
#include "InetAddress.h"
#include "TcpConnection.h"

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

bool waitReady(std::future<void> *future, int timeoutSeconds)
{
    return future->wait_for(std::chrono::seconds(timeoutSeconds)) ==
           std::future_status::ready;
}

bool receiveExactly(int fd, size_t expectedBytes, std::string *received)
{
    received->clear();
    received->reserve(expectedBytes);

    char buffer[4096];
    while (received->size() < expectedBytes)
    {
        const size_t remaining = expectedBytes - received->size();
        const size_t wanted = remaining < sizeof(buffer) ? remaining : sizeof(buffer);
        const ssize_t n = ::recv(fd, buffer, wanted, 0);
        if (n > 0)
        {
            received->append(buffer, static_cast<size_t>(n));
            continue;
        }
        if (n < 0 && errno == EINTR)
        {
            continue;
        }
        return false;
    }
    return true;
}

std::string makePayload()
{
    std::string payload(64 * 1024, '\0');
    for (size_t index = 0; index < payload.size(); ++index)
    {
        payload[index] = static_cast<char>('A' + (index % 26));
    }
    return payload;
}

} // namespace

int main()
{
    int sockets[2] = {-1, -1};
    expect(
        ::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets) == 0,
        "socketpair is created");
    if (sockets[0] < 0 || sockets[1] < 0)
    {
        return EXIT_FAILURE;
    }

    const int flags = ::fcntl(sockets[0], F_GETFL, 0);
    expect(flags >= 0, "connection socket flags are readable");
    expect(
        flags >= 0 && ::fcntl(sockets[0], F_SETFL, flags | O_NONBLOCK) == 0,
        "connection socket is non-blocking");

    struct timeval receiveTimeout;
    receiveTimeout.tv_sec = 3;
    receiveTimeout.tv_usec = 0;
    expect(
        ::setsockopt(
            sockets[1],
            SOL_SOCKET,
            SO_RCVTIMEO,
            &receiveTimeout,
            sizeof(receiveTimeout)) == 0,
        "peer receive timeout is configured");

    EventLoopThread ioThread;
    EventLoop *ioLoop = ioThread.startLoop();
    expect(ioLoop != nullptr, "I/O EventLoop starts");
    expect(!ioLoop->isInLoopThread(), "test calls send outside the I/O loop thread");

    std::promise<void> establishedPromise;
    std::future<void> establishedFuture = establishedPromise.get_future();
    std::promise<void> stringWriteCompletePromise;
    std::future<void> stringWriteCompleteFuture =
        stringWriteCompletePromise.get_future();
    std::promise<void> connectionWriteCompletePromise;
    std::future<void> connectionWriteCompleteFuture =
        connectionWriteCompletePromise.get_future();
    int writeCompleteCount = 0;

    TcpConnectionPtr connection(new TcpConnection(
        ioLoop,
        "cross-thread-send-test",
        sockets[0],
        InetAddress(),
        InetAddress()));
    connection->setConnectionCallback(
        [&establishedPromise](const TcpConnectionPtr &current) {
            if (current->connected())
            {
                establishedPromise.set_value();
            }
        });
    connection->setMessageCallback(
        [](const TcpConnectionPtr &, Buffer *buffer, Timestamp) {
            buffer->retrieveAll();
        });
    connection->setWriteCompleteCallback(
        [&](const TcpConnectionPtr &current) {
            ++writeCompleteCount;
            if (writeCompleteCount == 1)
            {
                stringWriteCompletePromise.set_value();
            }
            else if (writeCompleteCount == 2)
            {
                current->connectDestroyed();
                connectionWriteCompletePromise.set_value();
            }
        });

    ioLoop->runInLoop(
        std::bind(&TcpConnection::connectEstablished, connection));
    expect(waitReady(&establishedFuture, 2), "connection is established in I/O loop");

    // Scenario 1: keep the connection owner, but destroy the temporary string
    // before the I/O loop is allowed to execute the queued send.
    std::mutex stringBlockerMutex;
    std::condition_variable stringBlockerEntered;
    std::condition_variable stringBlockerReleased;
    bool stringBlockEntered = false;
    bool stringBlockReleased = false;
    ioLoop->queueInLoop([&]() {
        std::unique_lock<std::mutex> lock(stringBlockerMutex);
        stringBlockEntered = true;
        stringBlockerEntered.notify_one();
        stringBlockerReleased.wait(
            lock,
            [&stringBlockReleased]() { return stringBlockReleased; });
    });

    {
        std::unique_lock<std::mutex> lock(stringBlockerMutex);
        expect(
            stringBlockerEntered.wait_for(
                lock,
                std::chrono::seconds(2),
                [&stringBlockEntered]() { return stringBlockEntered; }),
            "I/O loop is blocked before the temporary-string send");
    }

    const std::string expectedStringPayload = makePayload();
    connection->send(std::string(expectedStringPayload));

    // Encourage reuse of the temporary string's released heap storage. This makes
    // a stale buf.c_str() pointer fail deterministically under AddressSanitizer and
    // very likely produce corrupted bytes in an ordinary build.
    std::vector<std::string> overwrittenStringStorage(
        128,
        std::string(expectedStringPayload.size(), 'X'));
    expect(
        !overwrittenStringStorage.empty(),
        "temporary string storage is overwritten");

    {
        std::lock_guard<std::mutex> lock(stringBlockerMutex);
        stringBlockReleased = true;
    }
    stringBlockerReleased.notify_one();

    std::string receivedStringPayload;
    expect(
        receiveExactly(
            sockets[1],
            expectedStringPayload.size(),
            &receivedStringPayload),
        "peer receives the temporary-string payload");
    expect(
        receivedStringPayload == expectedStringPayload,
        "queued send owns an uncorrupted string copy");
    expect(
        waitReady(&stringWriteCompleteFuture, 3),
        "temporary-string send completes in the I/O loop");

    // Scenario 2: now also release the caller's last shared_ptr while the queued
    // send is waiting. The task itself must keep TcpConnection alive.
    std::mutex connectionBlockerMutex;
    std::condition_variable connectionBlockerEntered;
    std::condition_variable connectionBlockerReleased;
    bool connectionBlockEntered = false;
    bool connectionBlockReleased = false;
    ioLoop->queueInLoop([&]() {
        std::unique_lock<std::mutex> lock(connectionBlockerMutex);
        connectionBlockEntered = true;
        connectionBlockerEntered.notify_one();
        connectionBlockerReleased.wait(
            lock,
            [&connectionBlockReleased]() { return connectionBlockReleased; });
    });

    {
        std::unique_lock<std::mutex> lock(connectionBlockerMutex);
        expect(
            connectionBlockerEntered.wait_for(
                lock,
                std::chrono::seconds(2),
                [&connectionBlockEntered]() { return connectionBlockEntered; }),
            "I/O loop is blocked before the connection-lifetime send");
    }

    std::string expectedConnectionPayload = makePayload();
    expectedConnectionPayload[0] = 'Z';
    std::weak_ptr<TcpConnection> weakConnection(connection);
    connection->send(std::string(expectedConnectionPayload));
    connection.reset();

    expect(
        !weakConnection.expired(),
        "queued send keeps TcpConnection alive until the I/O loop executes it");

    std::vector<std::string> overwrittenConnectionStorage(
        128,
        std::string(expectedConnectionPayload.size(), 'Y'));
    expect(
        !overwrittenConnectionStorage.empty(),
        "second temporary string storage is overwritten");

    {
        std::lock_guard<std::mutex> lock(connectionBlockerMutex);
        connectionBlockReleased = true;
    }
    connectionBlockerReleased.notify_one();

    std::string receivedConnectionPayload;
    expect(
        receiveExactly(
            sockets[1],
            expectedConnectionPayload.size(),
            &receivedConnectionPayload),
        "peer receives the connection-lifetime payload");
    expect(
        receivedConnectionPayload == expectedConnectionPayload,
        "connection-lifetime send keeps an uncorrupted string copy");
    expect(
        waitReady(&connectionWriteCompleteFuture, 3),
        "connection-lifetime send completes in the I/O loop");

    for (int attempt = 0; attempt < 100 && !weakConnection.expired(); ++attempt)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    expect(
        weakConnection.expired(),
        "TcpConnection is released after queued send and orderly Channel removal");

    ::close(sockets[1]);

    if (failures != 0)
    {
        std::cerr << failures << " cross-thread send assertion(s) failed\n";
        return EXIT_FAILURE;
    }

    std::cout
        << "Cross-thread send test passed: payload and connection lifetimes are safe\n";
    return EXIT_SUCCESS;
}
