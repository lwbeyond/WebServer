

#include "epoller.h"

#include <cassert>
#include <cerrno>
#include <unistd.h>

Epoller::Epoller(int maxEvent)
    : epollFd_(epoll_create1(EPOLL_CLOEXEC)),
      events_(static_cast<size_t>(maxEvent > 0 ? maxEvent : 1)) {
    assert(epollFd_ >= 0);
}

Epoller::~Epoller() {
    if(epollFd_ >= 0) {
        close(epollFd_);
    }
}

bool Epoller::AddFd(int fd, uint32_t events) {
    if(fd < 0) return false;
    epoll_event ev{};
    ev.data.fd = fd;
    ev.events = events;
    return 0 == epoll_ctl(epollFd_, EPOLL_CTL_ADD, fd, &ev);
}

bool Epoller::ModFd(int fd, uint32_t events) {
    if(fd < 0) return false;
    epoll_event ev{};
    ev.data.fd = fd;
    ev.events = events;
    return 0 == epoll_ctl(epollFd_, EPOLL_CTL_MOD, fd, &ev);
}

bool Epoller::DelFd(int fd) {
    if(fd < 0) return false;
    return 0 == epoll_ctl(epollFd_, EPOLL_CTL_DEL, fd, nullptr);
}

int Epoller::Wait(int timeoutMs) {
    int ret = epoll_wait(epollFd_, events_.data(), static_cast<int>(events_.size()), timeoutMs);
    if(ret < 0 && errno == EINTR) {
        return 0;
    }
    return ret;
}

int Epoller::GetEventFd(size_t i) const {
    assert(i < events_.size());
    return events_[i].data.fd;
}

uint32_t Epoller::GetEvents(size_t i) const {
    assert(i < events_.size());
    return events_[i].events;
}
