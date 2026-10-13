#pragma once

#include "noncopyable.h"

class InetAddress;

// 封装socket fd
class Socket : noncopyable
{
public:
    explicit Socket(int sockfd)
        : sockfd_(sockfd)
    {
    }
    ~Socket();
    //1.获取socket fd
    int fd() const { return sockfd_; }
    //2.绑定本地地址
    void bindAddress(const InetAddress &localaddr);
    //3.监听本地端口
    void listen();
    //4.接收新用户连接
    int accept(InetAddress *peeraddr);
   //5.关闭写端 socket
    void shutdownWrite();

    void setTcpNoDelay(bool on);  //设置Nagle算法，TCP_NODELAY选项，禁用Nagle算法
    void setReuseAddr(bool on);   //允许地址复用，设置SO_REUSEADDR选项，允许重用本地地址
    void setReusePort(bool on);   //允许端口复用，设置SO_REUSEPORT选项，允许多个套接字绑定到同一个端口
    void setKeepAlive(bool on);   //设置长连接，设置SO_KEEPALIVE选项，启用TCP keepalive机制，检测死连接

private:
    const int sockfd_;
};
