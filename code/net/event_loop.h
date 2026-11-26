/*
 * Event loop wrapper for epoll + timer.
 */
#ifndef EVENT_LOOP_H
#define EVENT_LOOP_H

#include <cstdint>
#include <functional>

#include "../server/epoller.h"
#include "../timer/heaptimer.h"

class EventLoop {
public:
    EventLoop();

    int Wait(int timeoutMs);
    bool AddFd(int fd, uint32_t events);
    bool ModFd(int fd, uint32_t events);
    bool DelFd(int fd);

    void AddTimer(int id, int timeoutMs, const TimeoutCallBack& cb);
    void AdjustTimer(int id, int timeoutMs);
    void CancelTimer(int id);
    int GetNextTimeout();

    int GetEventFd(size_t i) const;
    uint32_t GetEvents(size_t i) const;

private:
    Epoller epoller_;
    HeapTimer timer_;
};

#endif
