#include "net/acceptor.h"

#include <gtest/gtest.h>

#include <cerrno>
#include <cstdio>
#include <string>

#include <arpa/inet.h>
#include <netinet/in.h>

namespace {

int ListenBacklog(int port) {
    char command[80];
    std::snprintf(command, sizeof(command), "ss -ltnH sport = :%d", port);
    FILE* pipe = ::popen(command, "r");
    if(pipe == nullptr) {
        return -1;
    }
    int backlog = -1;
    char line[256];
    while(std::fgets(line, sizeof(line), pipe) != nullptr) {
        char state[32] = {};
        int recvQ = 0;
        int sendQ = 0;
        if(std::sscanf(line, "%31s %d %d", state, &recvQ, &sendQ) == 3) {
            backlog = sendQ;
        }
    }
    ::pclose(pipe);
    return backlog;
}

} // namespace

TEST(AcceptorTest, ListenBacklogIsAtLeast1024) {
    Acceptor acceptor;
    int port = 0;
    bool opened = false;
    for(int candidate = 18082; candidate < 18100; ++candidate) {
        if(acceptor.Open(candidate, false)) {
            port = candidate;
            opened = true;
            break;
        }
    }
    ASSERT_TRUE(opened) << "no free port in 18082-18099";

    const int backlog = ListenBacklog(port);
    if(backlog < 0) {
        GTEST_SKIP() << "ss did not report the listen socket";
    }
    EXPECT_GE(backlog, 1024);
}

TEST(AcceptorTest, AcceptOnEmptyQueueReturnsEagain) {
    Acceptor acceptor;
    bool opened = false;
    for(int candidate = 18100; candidate < 18120; ++candidate) {
        if(acceptor.Open(candidate, false)) {
            opened = true;
            break;
        }
    }
    ASSERT_TRUE(opened);

    sockaddr_in addr{};
    errno = 0;
    EXPECT_LT(acceptor.Accept(addr), 0);
    EXPECT_TRUE(errno == EAGAIN || errno == EWOULDBLOCK);
}
