#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "server/epoller.h"

#include <gtest/gtest.h>

#include <fcntl.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstdint>
#include <set>
#include <utility>
#include <vector>

namespace {

class Fd {
public:
    Fd() = default;
    explicit Fd(int fd) : fd_(fd) {}
    ~Fd() { Reset(); }

    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;

    Fd(Fd&& other) noexcept : fd_(other.fd_) { other.fd_ = -1; }
    Fd& operator=(Fd&& other) noexcept {
        if(this != &other) {
            Reset();
            fd_ = other.fd_;
            other.fd_ = -1;
        }
        return *this;
    }

    int Get() const { return fd_; }
    explicit operator bool() const { return fd_ >= 0; }

private:
    void Reset() {
        if(fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
    }

    int fd_ = -1;
};

void SetNonBlock(int fd) {
    int flags = ::fcntl(fd, F_GETFL, 0);
    ASSERT_GE(flags, 0);
    ASSERT_EQ(::fcntl(fd, F_SETFL, flags | O_NONBLOCK), 0);
}

struct Pipe {
    Fd read_end;
    Fd write_end;
};

Pipe MakePipe() {
    int fds[2] = {-1, -1};
    EXPECT_EQ(::pipe(fds), 0);
    SetNonBlock(fds[0]);
    SetNonBlock(fds[1]);
    return Pipe{Fd(fds[0]), Fd(fds[1])};
}

struct SocketPair {
    Fd first;
    Fd second;
};

SocketPair MakeSocketPair() {
    int fds[2] = {-1, -1};
    EXPECT_EQ(::socketpair(AF_UNIX, SOCK_STREAM, 0, fds), 0);
    SetNonBlock(fds[0]);
    SetNonBlock(fds[1]);
    return SocketPair{Fd(fds[0]), Fd(fds[1])};
}

} // namespace

TEST(EpollerTest, AddFdReportsReadable) {
    Fd efd(::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC));
    ASSERT_TRUE(efd);

    Epoller epoller;
    ASSERT_TRUE(epoller.AddFd(efd.Get(), EPOLLIN));

    const uint64_t one = 1;
    ASSERT_EQ(::write(efd.Get(), &one, sizeof(one)), static_cast<ssize_t>(sizeof(one)));

    ASSERT_EQ(epoller.Wait(200), 1);
    EXPECT_EQ(epoller.GetEventFd(0), efd.Get());
    EXPECT_TRUE(epoller.GetEvents(0) & EPOLLIN);
}

TEST(EpollerTest, WaitTimeoutReturnsZero) {
    Epoller idle;
    EXPECT_EQ(idle.Wait(40), 0);

    Pipe pipe = MakePipe();
    ASSERT_TRUE(pipe.read_end);
    Epoller epoller;
    ASSERT_TRUE(epoller.AddFd(pipe.read_end.Get(), EPOLLIN));
    EXPECT_EQ(epoller.Wait(40), 0);
}

TEST(EpollerTest, ModFdSwitchesInToOut) {
    SocketPair sockets = MakeSocketPair();
    ASSERT_TRUE(sockets.first);

    Epoller epoller;
    ASSERT_TRUE(epoller.AddFd(sockets.first.Get(), EPOLLIN));
    ASSERT_EQ(::send(sockets.second.Get(), "x", 1, 0), 1);

    ASSERT_EQ(epoller.Wait(200), 1);
    EXPECT_EQ(epoller.GetEventFd(0), sockets.first.Get());
    EXPECT_TRUE(epoller.GetEvents(0) & EPOLLIN);

    // Data stays buffered. EPOLLOUT alone must not keep reporting EPOLLIN.
    ASSERT_TRUE(epoller.ModFd(sockets.first.Get(), EPOLLOUT));
    ASSERT_EQ(epoller.Wait(200), 1);
    EXPECT_EQ(epoller.GetEventFd(0), sockets.first.Get());
    EXPECT_TRUE(epoller.GetEvents(0) & EPOLLOUT);
    EXPECT_FALSE(epoller.GetEvents(0) & EPOLLIN);
}

TEST(EpollerTest, DelFdStopsEvents) {
    Pipe pipe = MakePipe();
    ASSERT_TRUE(pipe.read_end);
    Epoller epoller;
    ASSERT_TRUE(epoller.AddFd(pipe.read_end.Get(), EPOLLIN));
    ASSERT_EQ(::write(pipe.write_end.Get(), "x", 1), 1);
    ASSERT_TRUE(epoller.DelFd(pipe.read_end.Get()));
    EXPECT_EQ(epoller.Wait(40), 0);
}

TEST(EpollerTest, NegativeFdRejected) {
    Epoller epoller;
    EXPECT_FALSE(epoller.AddFd(-1, EPOLLIN));
    EXPECT_FALSE(epoller.ModFd(-1, EPOLLIN));
    EXPECT_FALSE(epoller.DelFd(-1));
    EXPECT_FALSE(epoller.AddFd(-7, EPOLLOUT));
}

TEST(EpollerTest, AddDuplicateFdFails) {
    Pipe pipe = MakePipe();
    ASSERT_TRUE(pipe.read_end);
    Epoller epoller;
    ASSERT_TRUE(epoller.AddFd(pipe.read_end.Get(), EPOLLIN));
    EXPECT_FALSE(epoller.AddFd(pipe.read_end.Get(), EPOLLIN | EPOLLOUT));

    ASSERT_EQ(::write(pipe.write_end.Get(), "x", 1), 1);
    ASSERT_EQ(epoller.Wait(200), 1);
    EXPECT_EQ(epoller.GetEventFd(0), pipe.read_end.Get());
}

TEST(EpollerTest, ModDelUnregisteredFdFails) {
    Pipe pipe = MakePipe();
    ASSERT_TRUE(pipe.read_end);
    Epoller epoller;
    EXPECT_FALSE(epoller.ModFd(pipe.read_end.Get(), EPOLLIN));
    EXPECT_FALSE(epoller.DelFd(pipe.read_end.Get()));
    EXPECT_FALSE(epoller.ModFd(pipe.write_end.Get(), EPOLLOUT));
}

TEST(EpollerTest, ClosedFdRejected) {
    Pipe pipe = MakePipe();
    ASSERT_TRUE(pipe.read_end);
    Epoller epoller;
    const int fd = pipe.read_end.Get();
    ASSERT_TRUE(epoller.AddFd(fd, EPOLLIN));
    ASSERT_EQ(::write(pipe.write_end.Get(), "x", 1), 1);

    // Closing the fd removes it from the interest list.
    pipe.read_end = Fd();
    EXPECT_EQ(epoller.Wait(40), 0);
    EXPECT_FALSE(epoller.ModFd(fd, EPOLLIN));
    EXPECT_FALSE(epoller.DelFd(fd));
    EXPECT_FALSE(epoller.AddFd(fd, EPOLLIN));
}

TEST(EpollerTest, OneShotNeedsRearm) {
    Pipe pipe = MakePipe();
    ASSERT_TRUE(pipe.read_end);
    Epoller epoller;
    ASSERT_TRUE(epoller.AddFd(pipe.read_end.Get(), EPOLLIN | EPOLLONESHOT));
    ASSERT_EQ(::write(pipe.write_end.Get(), "a", 1), 1);

    ASSERT_EQ(epoller.Wait(200), 1);
    EXPECT_EQ(epoller.GetEventFd(0), pipe.read_end.Get());
    EXPECT_TRUE(epoller.GetEvents(0) & EPOLLIN);

    ASSERT_EQ(::write(pipe.write_end.Get(), "b", 1), 1);
    EXPECT_EQ(epoller.Wait(40), 0);

    ASSERT_TRUE(epoller.ModFd(pipe.read_end.Get(), EPOLLIN | EPOLLONESHOT));
    ASSERT_EQ(epoller.Wait(200), 1);
    EXPECT_EQ(epoller.GetEventFd(0), pipe.read_end.Get());
    EXPECT_TRUE(epoller.GetEvents(0) & EPOLLIN);
}

TEST(EpollerTest, EdgeTriggeredFiresOnceUntilMoreData) {
    Pipe pipe = MakePipe();
    ASSERT_TRUE(pipe.read_end);
    Epoller epoller;
    ASSERT_TRUE(epoller.AddFd(pipe.read_end.Get(), EPOLLIN | EPOLLET));

    ASSERT_EQ(::write(pipe.write_end.Get(), "a", 1), 1);
    ASSERT_EQ(epoller.Wait(200), 1);
    EXPECT_EQ(epoller.GetEventFd(0), pipe.read_end.Get());
    EXPECT_TRUE(epoller.GetEvents(0) & EPOLLIN);

    // Unread bytes must not produce another edge.
    EXPECT_EQ(epoller.Wait(40), 0);

    ASSERT_EQ(::write(pipe.write_end.Get(), "b", 1), 1);
    ASSERT_EQ(epoller.Wait(200), 1);
    EXPECT_EQ(epoller.GetEventFd(0), pipe.read_end.Get());
    EXPECT_TRUE(epoller.GetEvents(0) & EPOLLIN);
}

TEST(EpollerTest, WaitRespectsMaxEventCapacity) {
    constexpr int kReady = 5;
    Epoller epoller(2);
    std::vector<Pipe> pipes;
    pipes.reserve(kReady);
    std::set<int> read_fds;
    for(int i = 0; i < kReady; ++i) {
        pipes.push_back(MakePipe());
        ASSERT_TRUE(pipes.back().read_end);
        ASSERT_TRUE(epoller.AddFd(pipes.back().read_end.Get(), EPOLLIN));
        ASSERT_EQ(::write(pipes.back().write_end.Get(), "x", 1), 1);
        read_fds.insert(pipes.back().read_end.Get());
    }

    auto take = [&](int expected) {
        const int n = epoller.Wait(200);
        ASSERT_EQ(n, expected);
        for(int i = 0; i < n; ++i) {
            const int fd = epoller.GetEventFd(i);
            EXPECT_TRUE(epoller.GetEvents(i) & EPOLLIN);
            ASSERT_EQ(read_fds.erase(fd), 1u);
            char byte = 0;
            ASSERT_EQ(::read(fd, &byte, 1), 1);
        }
    };

    take(2);
    take(2);
    take(1);
    EXPECT_TRUE(read_fds.empty());
    EXPECT_EQ(epoller.Wait(40), 0);
}

TEST(EpollerTest, PeerCloseReportsHangup) {
    SocketPair sockets = MakeSocketPair();
    ASSERT_TRUE(sockets.first);
    Epoller epoller;
    ASSERT_TRUE(epoller.AddFd(sockets.first.Get(), EPOLLIN | EPOLLRDHUP));
    sockets.second = Fd();

    ASSERT_EQ(epoller.Wait(200), 1);
    EXPECT_EQ(epoller.GetEventFd(0), sockets.first.Get());
    EXPECT_TRUE(epoller.GetEvents(0) & (EPOLLRDHUP | EPOLLHUP));
}

TEST(EpollerTest, OneShotEdgeRearmReportsPendingData) {
    Pipe pipe = MakePipe();
    ASSERT_TRUE(pipe.read_end);
    Epoller epoller;
    ASSERT_TRUE(epoller.AddFd(pipe.read_end.Get(), EPOLLIN | EPOLLET | EPOLLONESHOT));

    ASSERT_EQ(::write(pipe.write_end.Get(), "a", 1), 1);
    ASSERT_EQ(epoller.Wait(200), 1);
    EXPECT_TRUE(epoller.GetEvents(0) & EPOLLIN);

    // Bytes that arrive while ONESHOT has disarmed the fd must become visible
    // again when the server ModFd's the connection back to ET|ONESHOT.
    ASSERT_EQ(::write(pipe.write_end.Get(), "b", 1), 1);
    EXPECT_EQ(epoller.Wait(40), 0);
    ASSERT_TRUE(epoller.ModFd(pipe.read_end.Get(), EPOLLIN | EPOLLET | EPOLLONESHOT));
    ASSERT_EQ(epoller.Wait(200), 1);
    EXPECT_EQ(epoller.GetEventFd(0), pipe.read_end.Get());
    EXPECT_TRUE(epoller.GetEvents(0) & EPOLLIN);
}

// A non-positive capacity is clamped so Wait can still report a ready fd.
TEST(EpollerTest, ZeroCapacityReportsReadyFd) {
    Pipe pipe = MakePipe();
    ASSERT_TRUE(pipe.read_end);
    Epoller epoller(0);
    ASSERT_TRUE(epoller.AddFd(pipe.read_end.Get(), EPOLLIN));
    ASSERT_EQ(::write(pipe.write_end.Get(), "x", 1), 1);
    EXPECT_EQ(epoller.Wait(200), 1);
    EXPECT_EQ(epoller.GetEventFd(0), pipe.read_end.Get());
}
