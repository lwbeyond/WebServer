#include "http/httpconn.h"

#include <gtest/gtest.h>

#include <cerrno>
#include <cstdint>
#include <thread>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace {

class EtFlag {
public:
    explicit EtFlag(bool value) : previous_(HttpConn::isET) {
        HttpConn::isET = value;
    }

    ~EtFlag() {
        HttpConn::isET = previous_;
    }

private:
    bool previous_;
};

int MakeSocketPair(int fds[2]) {
    if(::socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0) {
        return -1;
    }
    const int flags = ::fcntl(fds[0], F_GETFL, 0);
    if(flags < 0 || ::fcntl(fds[0], F_SETFL, flags | O_NONBLOCK) < 0) {
        ::close(fds[0]);
        ::close(fds[1]);
        return -1;
    }
    return 0;
}

sockaddr_in LocalAddr(uint16_t port) {
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return addr;
}

} // namespace

TEST(HttpConnTest, CloseIsIdempotentAcrossThreads) {
    int fds[2] = {-1, -1};
    ASSERT_EQ(MakeSocketPair(fds), 0);
    const int before = HttpConn::userCount.load();
    int owned = -1;
    {
        HttpConn conn;
        conn.init(fds[0], LocalAddr(18080));
        owned = conn.GetFd();
        const uint64_t generation = conn.Generation();
        EXPECT_GT(generation, 0u);
        std::thread first([&conn] { conn.Close(); });
        std::thread second([&conn] { conn.Close(); });
        first.join();
        second.join();
        EXPECT_TRUE(conn.IsClosed());
        EXPECT_EQ(HttpConn::userCount.load(), before);
        const int reused = ::open("/dev/null", O_RDONLY);
        ASSERT_EQ(reused, owned);
        EXPECT_GE(::fcntl(reused, F_GETFD), 0);
        conn.Close();
        EXPECT_GE(::fcntl(reused, F_GETFD), 0);
        ::close(reused);
    }
    ::close(fds[1]);
}

TEST(HttpConnTest, EdgeReadKeepsBytesWhenPeerSendsFin) {
    EtFlag et(true);
    int fds[2] = {-1, -1};
    ASSERT_EQ(MakeSocketPair(fds), 0);

    const int before = HttpConn::userCount.load();
    {
        HttpConn conn;
        const sockaddr_in addr = LocalAddr(18080);
        conn.init(fds[0], addr);
        fds[0] = -1;

        const char msg[] = "GET /index.html HTTP/1.1\r\nHost: localhost\r\n\r\n";
        const ssize_t msgLen = static_cast<ssize_t>(sizeof(msg) - 1);
        ASSERT_EQ(::write(fds[1], msg, static_cast<size_t>(msgLen)), msgLen);
        ASSERT_EQ(::shutdown(fds[1], SHUT_WR), 0);

        int err = 0;
        EXPECT_EQ(conn.read(&err), msgLen);

        err = 0;
        EXPECT_EQ(conn.read(&err), 0);
    }
    EXPECT_EQ(HttpConn::userCount.load(), before);
    ::close(fds[1]);
}

TEST(HttpConnTest, GetPortReturnsHostOrder) {
    int fds[2] = {-1, -1};
    ASSERT_EQ(MakeSocketPair(fds), 0);
    HttpConn conn;
    conn.init(fds[0], LocalAddr(18080));
    EXPECT_EQ(conn.GetPort(), 18080);
    ::close(fds[1]);
}

TEST(HttpConnTest, EdgeReadReturnsBytesBeforeEagain) {
    EtFlag et(true);
    int fds[2] = {-1, -1};
    ASSERT_EQ(MakeSocketPair(fds), 0);

    HttpConn conn;
    const sockaddr_in addr = LocalAddr(9);
    conn.init(fds[0], addr);

    ASSERT_EQ(::write(fds[1], "abc", 3), 3);
    int err = 0;
    EXPECT_EQ(conn.read(&err), 3);

    err = 0;
    const ssize_t again = conn.read(&err);
    EXPECT_LT(again, 0);
    EXPECT_EQ(err, EAGAIN);
    ::close(fds[1]);
}
