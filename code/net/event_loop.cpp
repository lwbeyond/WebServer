/*
 * Event loop wrapper for epoll + timer.
 */
#include "event_loop.h"

EventLoop::EventLoop() = default;

int EventLoop::Wait(int timeoutMs) {
    return epoller_.Wait(timeoutMs);
}

bool EventLoop::AddFd(int fd, uint32_t events) {
    return epoller_.AddFd(fd, events);
}

bool EventLoop::ModFd(int fd, uint32_t events) {
    return epoller_.ModFd(fd, events);
}

bool EventLoop::DelFd(int fd) {
    return epoller_.DelFd(fd);
}

void EventLoop::AddTimer(int id, int timeoutMs, const TimeoutCallBack& cb) {
    timer_.Add(id, MS(timeoutMs), cb);
}

void EventLoop::AdjustTimer(int id, int timeoutMs) {
    timer_.Adjust(id, MS(timeoutMs));
}

void EventLoop::CancelTimer(int id) {
    timer_.Cancel(id);
}

int EventLoop::GetNextTimeout() {
    return timer_.NextTimeout();
}

int EventLoop::GetEventFd(size_t i) const {
    return epoller_.GetEventFd(i);
}

uint32_t EventLoop::GetEvents(size_t i) const {
    return epoller_.GetEvents(i);
}
