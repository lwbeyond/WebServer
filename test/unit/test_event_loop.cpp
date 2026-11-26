#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "net/event_loop.h"

#include <gtest/gtest.h>

#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <vector>

namespace {

class Fd {
public:
    explicit Fd(int fd = -1) : fd_(fd) {}
    ~Fd() { if(fd_ >= 0) ::close(fd_); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    Fd(Fd&& other) noexcept : fd_(other.fd_) { other.fd_ = -1; }
    Fd& operator=(Fd&& other) noexcept {
        if(this != &other) {
            if(fd_ >= 0) ::close(fd_);
            fd_ = other.fd_;
            other.fd_ = -1;
        }
        return *this;
    }
    int Get() const { return fd_; }
    explicit operator bool() const { return fd_ >= 0; }

private:
    int fd_;
};

void SetNonBlock(int fd) {
    int flags = ::fcntl(fd, F_GETFL, 0);
    ASSERT_GE(flags, 0);
    ASSERT_EQ(::fcntl(fd, F_SETFL, flags | O_NONBLOCK), 0);
}

} // namespace

TEST(EventLoopTest, ForwardsFdOpsAndEvents) {
    int raw[2] = {-1, -1};
    ASSERT_EQ(::socketpair(AF_UNIX, SOCK_STREAM, 0, raw), 0);
    Fd first(raw[0]);
    Fd second(raw[1]);
    SetNonBlock(first.Get());
    SetNonBlock(second.Get());

    EventLoop loop;
    ASSERT_TRUE(loop.AddFd(first.Get(), EPOLLIN));
    EXPECT_FALSE(loop.AddFd(first.Get(), EPOLLIN));
    EXPECT_FALSE(loop.AddFd(-1, EPOLLIN));
    EXPECT_FALSE(loop.ModFd(-3, EPOLLOUT));
    EXPECT_FALSE(loop.DelFd(-4));

    ASSERT_EQ(::send(second.Get(), "z", 1, 0), 1);
    ASSERT_EQ(loop.Wait(200), 1);
    EXPECT_EQ(loop.GetEventFd(0), first.Get());
    EXPECT_TRUE(loop.GetEvents(0) & EPOLLIN);

    ASSERT_TRUE(loop.ModFd(first.Get(), EPOLLOUT));
    ASSERT_EQ(loop.Wait(200), 1);
    EXPECT_EQ(loop.GetEventFd(0), first.Get());
    EXPECT_TRUE(loop.GetEvents(0) & EPOLLOUT);
    EXPECT_FALSE(loop.GetEvents(0) & EPOLLIN);

    ASSERT_TRUE(loop.DelFd(first.Get()));
    EXPECT_FALSE(loop.DelFd(first.Get()));
    EXPECT_EQ(loop.Wait(40), 0);
}

TEST(EventLoopTest, AddAdjustAndGetNextTimeout) {
    EventLoop loop;
    bool fired = false;
    loop.AddTimer(1, 4000, [&fired] { fired = true; });
    loop.AddTimer(2, 8000, [&fired] { fired = true; });

    int next = loop.GetNextTimeout();
    EXPECT_FALSE(fired);
    EXPECT_GT(next, 3000);
    EXPECT_LE(next, 4000);

    // Lengthening timer 1 lets timer 2 become the next timeout.
    loop.AdjustTimer(1, 12000);
    next = loop.GetNextTimeout();
    EXPECT_FALSE(fired);
    EXPECT_GT(next, 7000);
    EXPECT_LE(next, 8000);

    loop.AdjustTimer(99, 10);
    next = loop.GetNextTimeout();
    EXPECT_GT(next, 7000);
    EXPECT_LE(next, 8000);
}

TEST(EventLoopTest, CancelTimerDropsCallback) {
    EventLoop loop;
    int fired = 0;
    loop.AddTimer(1, -1000, [&fired] { fired += 1; });
    loop.AddTimer(2, -500, [&fired] { fired += 10; });
    loop.CancelTimer(1);
    loop.CancelTimer(1);
    const int next = loop.GetNextTimeout();
    EXPECT_EQ(fired, 10);
    EXPECT_EQ(next, -1);
}

TEST(EventLoopTest, GetNextTimeoutFiresExpiredCallbacks) {
    EventLoop loop;
    std::vector<int> fired;
    loop.AddTimer(2, -2000, [&fired] { fired.push_back(2); });
    loop.AddTimer(1, 0, [&fired] { fired.push_back(1); });
    loop.AddTimer(3, 60000, [&fired] { fired.push_back(3); });

    const int next = loop.GetNextTimeout();
    EXPECT_EQ(fired, (std::vector<int>{2, 1}));
    EXPECT_GT(next, 50000);
    EXPECT_LE(next, 60000);
}

TEST(EventLoopTest, TimerTimeoutDrivesEpollWait) {
    int raw[2] = {-1, -1};
    ASSERT_EQ(::pipe(raw), 0);
    Fd read_end(raw[0]);
    Fd write_end(raw[1]);

    EventLoop loop;
    ASSERT_TRUE(loop.AddFd(read_end.Get(), EPOLLIN));

    bool fired = false;
    loop.AddTimer(7, 200, [&fired] { fired = true; });
    const int timeout = loop.GetNextTimeout();
    ASSERT_GT(timeout, 100);
    ASSERT_LE(timeout, 200);
    ASSERT_FALSE(fired);

    const auto start = std::chrono::steady_clock::now();
    const int events = loop.Wait(timeout);
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start);

    EXPECT_EQ(events, 0);
    EXPECT_GE(elapsed.count(), timeout - 40);
    EXPECT_FALSE(fired);

    const int after = loop.GetNextTimeout();
    EXPECT_TRUE(fired);
    EXPECT_EQ(after, -1);
}
