/*
 * Acceptor wrapper for listen socket.
 */
#include "acceptor.h"

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

#include "../log/log.h"

Acceptor::Acceptor() : listenFd_(-1) {}

Acceptor::~Acceptor() {
    if(listenFd_ >= 0) {
        close(listenFd_);
    }
}

bool Acceptor::Open(int port, bool openLinger) {
    if(port > 65535 || port < 1024) {
        LOG_ERROR("Port:%d error!", port);
        return false;
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(static_cast<uint16_t>(port));

    listenFd_ = socket(AF_INET, SOCK_STREAM, 0);
    if(listenFd_ < 0) {
        LOG_ERROR("Create socket error! errno=%d", errno);
        return false;
    }

    struct linger optLinger = { 0 };
    if(openLinger) {
        optLinger.l_onoff = 1;
        optLinger.l_linger = 1;
    }

    if(setsockopt(listenFd_, SOL_SOCKET, SO_LINGER, &optLinger, sizeof(optLinger)) < 0) {
        LOG_ERROR("Init linger error! errno=%d", errno);
        close(listenFd_);
        listenFd_ = -1;
        return false;
    }

    int optval = 1;
    if(setsockopt(listenFd_, SOL_SOCKET, SO_REUSEADDR, &optval, sizeof(optval)) < 0) {
        LOG_ERROR("set socket SO_REUSEADDR error! errno=%d", errno);
        close(listenFd_);
        listenFd_ = -1;
        return false;
    }

    if(bind(listenFd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        LOG_ERROR("Bind Port:%d error! errno=%d", port, errno);
        close(listenFd_);
        listenFd_ = -1;
        return false;
    }

    constexpr int kListenBacklog = 1024;
    if(listen(listenFd_, kListenBacklog) < 0) {
        LOG_ERROR("Listen port:%d error! errno=%d", port, errno);
        close(listenFd_);
        listenFd_ = -1;
        return false;
    }

    SetFdNonblock_(listenFd_);
    LOG_INFO("Server port:%d", port);
    return true;
}

int Acceptor::Fd() const {
    return listenFd_;
}

int Acceptor::Accept(sockaddr_in& addr) {
    socklen_t len = sizeof(addr);
    return accept(listenFd_, reinterpret_cast<sockaddr*>(&addr), &len);
}

int Acceptor::SetFdNonblock_(int fd) {
    if(fd < 0) {
        return -1;
    }
    int flags = fcntl(fd, F_GETFL, 0);
    if(flags < 0) {
        return -1;
    }
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}
