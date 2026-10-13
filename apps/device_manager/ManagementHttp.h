#pragma once
#include <map>
#include "TcpServer.h"
#include "TimerId.h"
#include "ManagementState.h"

// One short request per connection, all HTTP callbacks on the main EventLoop.
class ManagementHttp {
public:
    ManagementHttp(EventLoop *loop, uint16_t port, ManagementState &state);
    void start();
private:
    void onConnection(const TcpConnectionPtr &connection);
    void onMessage(const TcpConnectionPtr &connection, Buffer *buffer, Timestamp);
    void respond(const TcpConnectionPtr &connection, const std::string &status,
                 const std::string &body, const std::string &type="application/json; charset=utf-8");
    struct Request { TimerId timer; bool done=false; };
    EventLoop *loop_;
    ManagementState &state_;
    std::string authority_, localhostAuthority_;
    std::map<std::string, Request> requests_;
    // Destroy the main-loop server while callback state is still alive.
    TcpServer server_;
};
