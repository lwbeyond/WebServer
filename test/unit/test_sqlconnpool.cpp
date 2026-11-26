#include "fake_mysql.h"
#include "pool/sqlconnRAII.h"
#include "pool/sqlconnpool.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <future>
#include <mutex>
#include <set>
#include <thread>
#include <unordered_set>
#include <vector>

#include <csignal>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {

class ScopedStderrSilence {
public:
    ScopedStderrSilence() {
        devnull_ = ::open("/dev/null", O_WRONLY);
        saved_ = ::dup(STDERR_FILENO);
        if(devnull_ >= 0 && saved_ >= 0) {
            ::dup2(devnull_, STDERR_FILENO);
        }
    }

    ~ScopedStderrSilence() {
        if(saved_ >= 0) {
            ::dup2(saved_, STDERR_FILENO);
            ::close(saved_);
        }
        if(devnull_ >= 0) {
            ::close(devnull_);
        }
    }

private:
    int saved_ = -1;
    int devnull_ = -1;
};

class SqlConnPoolTest : public ::testing::Test {
protected:
    void SetUp() override {
        SqlConnPool::Instance()->ClosePool();
        fake_mysql::Reset();
    }

    void TearDown() override {
        SqlConnPool::Instance()->ClosePool();
        EXPECT_EQ(fake_mysql::DoubleCloseCount(), 0);
        EXPECT_EQ(fake_mysql::LiveCount(), 0);
        EXPECT_EQ(fake_mysql::DoubleFreeResultCount(), 0);
        EXPECT_EQ(fake_mysql::LiveResultCount(), 0);
        fake_mysql::Reset();
    }

    SqlConnPool* pool() { return SqlConnPool::Instance(); }

    bool InitPool(int size) {
        return pool()->Init("127.0.0.1", 3306, "user", "pwd", "db", size);
    }
};

} // namespace

TEST_F(SqlConnPoolTest, InitSuccessCounts) {
    ASSERT_TRUE(InitPool(6));
    EXPECT_EQ(pool()->GetFreeConnCount(), 6);
    EXPECT_EQ(fake_mysql::LiveCount(), 6);
    EXPECT_EQ(fake_mysql::InitCount(), 6);
    EXPECT_EQ(fake_mysql::ConnectAttemptCount(), 6);
    EXPECT_EQ(fake_mysql::ConnectSuccessCount(), 6);
    EXPECT_EQ(fake_mysql::CloseCount(), 0);
}

TEST_F(SqlConnPoolTest, PartialConnectFailureCapsPool) {
    fake_mysql::SetConnectSuccessLimit(3);
    {
        ScopedStderrSilence silence;
        ASSERT_TRUE(InitPool(5));
    }
    EXPECT_EQ(fake_mysql::ConnectAttemptCount(), 5);
    EXPECT_EQ(fake_mysql::ConnectSuccessCount(), 3);
    EXPECT_EQ(fake_mysql::CloseCount(), 2);
    EXPECT_EQ(pool()->GetFreeConnCount(), 3);
    EXPECT_EQ(fake_mysql::LiveCount(), 3);

    std::vector<MYSQL*> held;
    for(int i = 0; i < 3; ++i) {
        MYSQL* handle = pool()->GetConn();
        ASSERT_NE(handle, nullptr);
        held.push_back(handle);
    }
    EXPECT_EQ(pool()->GetFreeConnCount(), 0);

    std::atomic<bool> entered{false};
    auto blocked = std::async(std::launch::async, [&] {
        entered.store(true);
        return pool()->GetConn();
    });
    const auto entered_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while(!entered.load() && std::chrono::steady_clock::now() < entered_deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    ASSERT_TRUE(entered.load());
    EXPECT_EQ(blocked.wait_for(std::chrono::milliseconds(200)), std::future_status::timeout);

    pool()->FreeConn(held.back());
    held.pop_back();
    ASSERT_EQ(blocked.wait_for(std::chrono::seconds(2)), std::future_status::ready);
    MYSQL* extra = blocked.get();
    ASSERT_NE(extra, nullptr);
    pool()->FreeConn(extra);
    for(MYSQL* handle : held) {
        pool()->FreeConn(handle);
    }
    EXPECT_EQ(pool()->GetFreeConnCount(), 3);
}

TEST_F(SqlConnPoolTest, AllConnectsFail) {
    fake_mysql::SetConnectSuccessLimit(0);
    {
        ScopedStderrSilence silence;
        EXPECT_FALSE(InitPool(4));
    }
    EXPECT_EQ(pool()->GetConn(), nullptr);
    EXPECT_EQ(pool()->GetFreeConnCount(), 0);
    EXPECT_EQ(fake_mysql::LiveCount(), 0);
    EXPECT_EQ(fake_mysql::ConnectAttemptCount(), 4);
    EXPECT_EQ(fake_mysql::CloseCount(), 4);

    pool()->ClosePool();
    fake_mysql::Reset();
    fake_mysql::SetInitFailureCount(3);
    {
        ScopedStderrSilence silence;
        EXPECT_FALSE(InitPool(3));
    }
    EXPECT_EQ(pool()->GetConn(), nullptr);
    EXPECT_EQ(fake_mysql::InitCount(), 3);
    EXPECT_EQ(fake_mysql::LiveCount(), 0);
    EXPECT_EQ(fake_mysql::ConnectAttemptCount(), 0);
}

TEST_F(SqlConnPoolTest, GetAndFreeUpdateFreeCount) {
    ASSERT_TRUE(InitPool(3));
    EXPECT_EQ(pool()->GetFreeConnCount(), 3);

    MYSQL* first = pool()->GetConn();
    MYSQL* second = pool()->GetConn();
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    ASSERT_NE(first, second);
    EXPECT_EQ(pool()->GetFreeConnCount(), 1);

    pool()->FreeConn(first);
    EXPECT_EQ(pool()->GetFreeConnCount(), 2);
    pool()->FreeConn(second);
    EXPECT_EQ(pool()->GetFreeConnCount(), 3);
}

TEST_F(SqlConnPoolTest, ExhaustionBlocksUntilFree) {
    ASSERT_TRUE(InitPool(2));
    MYSQL* first = pool()->GetConn();
    MYSQL* second = pool()->GetConn();
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);

    std::atomic<bool> entered{false};
    auto blocked = std::async(std::launch::async, [&] {
        entered.store(true);
        return pool()->GetConn();
    });
    const auto entered_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while(!entered.load() && std::chrono::steady_clock::now() < entered_deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    ASSERT_TRUE(entered.load());
    EXPECT_EQ(blocked.wait_for(std::chrono::milliseconds(200)), std::future_status::timeout);

    pool()->FreeConn(first);
    ASSERT_EQ(blocked.wait_for(std::chrono::seconds(2)), std::future_status::ready);
    MYSQL* third = blocked.get();
    EXPECT_EQ(third, first);

    pool()->FreeConn(second);
    pool()->FreeConn(third);
    EXPECT_EQ(pool()->GetFreeConnCount(), 2);
}

TEST_F(SqlConnPoolTest, FreeNullIsNoop) {
    ASSERT_TRUE(InitPool(1));
    const int closes = fake_mysql::CloseCount();
    pool()->FreeConn(nullptr);
    EXPECT_EQ(fake_mysql::CloseCount(), closes);
    EXPECT_EQ(pool()->GetFreeConnCount(), 1);
    EXPECT_EQ(fake_mysql::LiveCount(), 1);
}

TEST_F(SqlConnPoolTest, ConcurrentLeaseHammer) {
    constexpr int kPool = 4;
    constexpr int kThreads = 16;
    constexpr int kIters = 2000;
    ASSERT_TRUE(InitPool(kPool));

    std::set<MYSQL*> original;
    for(int i = 0; i < kPool; ++i) {
        MYSQL* handle = pool()->GetConn();
        ASSERT_NE(handle, nullptr);
        original.insert(handle);
    }
    for(MYSQL* handle : original) {
        pool()->FreeConn(handle);
    }

    std::mutex inflight_mu;
    std::unordered_set<MYSQL*> inflight;
    std::atomic<int> current{0};
    std::atomic<int> max_seen{0};
    std::atomic<bool> bad{false};

    auto worker = [&] {
        for(int i = 0; i < kIters; ++i) {
            SqlConnLease lease(pool());
            if(!lease) {
                bad.store(true);
                return;
            }
            MYSQL* handle = lease.Get();
            {
                std::lock_guard<std::mutex> lock(inflight_mu);
                if(!inflight.insert(handle).second) {
                    bad.store(true);
                }
            }
            const int now = current.fetch_add(1) + 1;
            int seen = max_seen.load();
            while(now > seen && !max_seen.compare_exchange_weak(seen, now)) {}
            current.fetch_sub(1);
            {
                std::lock_guard<std::mutex> lock(inflight_mu);
                inflight.erase(handle);
            }
        }
    };

    std::vector<std::thread> threads;
    threads.reserve(kThreads);
    for(int i = 0; i < kThreads; ++i) {
        threads.emplace_back(worker);
    }
    for(std::thread& thread : threads) {
        thread.join();
    }

    EXPECT_FALSE(bad.load());
    EXPECT_LE(max_seen.load(), kPool);
    EXPECT_EQ(current.load(), 0);
    EXPECT_EQ(pool()->GetFreeConnCount(), kPool);
    EXPECT_EQ(fake_mysql::LiveCount(), kPool);
    EXPECT_EQ(fake_mysql::CloseCount(), 0);

    std::set<MYSQL*> after;
    for(int i = 0; i < kPool; ++i) {
        MYSQL* handle = pool()->GetConn();
        ASSERT_NE(handle, nullptr);
        after.insert(handle);
    }
    EXPECT_EQ(after, original);
    for(MYSQL* handle : after) {
        pool()->FreeConn(handle);
    }
}

TEST_F(SqlConnPoolTest, LeaseRaiiAndMove) {
    ASSERT_TRUE(InitPool(3));
    MYSQL* first = nullptr;
    MYSQL* second = nullptr;
    {
        SqlConnLease a(pool());
        ASSERT_TRUE(a);
        first = a.Get();

        SqlConnLease moved(std::move(a));
        EXPECT_FALSE(a);
        EXPECT_EQ(a.Get(), nullptr);
        EXPECT_TRUE(moved);
        EXPECT_EQ(moved.Get(), first);

        SqlConnLease other(pool());
        ASSERT_TRUE(other);
        second = other.Get();
        EXPECT_EQ(pool()->GetFreeConnCount(), 1);

        other = std::move(moved);
        EXPECT_FALSE(moved);
        EXPECT_EQ(other.Get(), first);
        EXPECT_EQ(pool()->GetFreeConnCount(), 2);

        SqlConnLease self(pool());
        MYSQL* third = self.Get();
        ASSERT_NE(third, nullptr);
        self = std::move(self);
        EXPECT_TRUE(self);
        EXPECT_EQ(self.Get(), third);
    }
    EXPECT_EQ(pool()->GetFreeConnCount(), 3);
    EXPECT_TRUE(fake_mysql::IsLive(first));
    EXPECT_TRUE(fake_mysql::IsLive(second));
    EXPECT_EQ(fake_mysql::CloseCount(), 0);
    EXPECT_EQ(fake_mysql::DoubleCloseCount(), 0);
}

TEST_F(SqlConnPoolTest, LeaseWhenClosedIsFalse) {
    {
        SqlConnLease closed(pool());
        EXPECT_FALSE(closed);
        EXPECT_EQ(closed.Get(), nullptr);
    }

    ASSERT_TRUE(InitPool(1));
    pool()->ClosePool();
    SqlConnLease after(pool());
    EXPECT_FALSE(after);
    EXPECT_EQ(pool()->GetConn(), nullptr);
    EXPECT_EQ(fake_mysql::LiveCount(), 0);
}

TEST_F(SqlConnPoolTest, ClosePoolThenFreeClosesLeased) {
    ASSERT_TRUE(InitPool(2));
    MYSQL* leased = pool()->GetConn();
    ASSERT_NE(leased, nullptr);
    ASSERT_EQ(pool()->GetFreeConnCount(), 1);

    pool()->ClosePool();
    EXPECT_TRUE(fake_mysql::IsLive(leased));
    EXPECT_EQ(fake_mysql::LiveCount(), 1);

    pool()->FreeConn(leased);
    EXPECT_FALSE(fake_mysql::IsLive(leased));
    EXPECT_EQ(fake_mysql::LiveCount(), 0);
    EXPECT_EQ(fake_mysql::DoubleCloseCount(), 0);
    EXPECT_EQ(pool()->GetConn(), nullptr);
}

TEST_F(SqlConnPoolTest, MySqlResultOwnsRows) {
    {
        MySqlResult empty;
        EXPECT_FALSE(empty);
        EXPECT_EQ(empty.FetchRow(), nullptr);
        EXPECT_EQ(empty.Get(), nullptr);
    }

    MYSQL_RES* raw = fake_mysql::MakeResult({{"old"}});
    MYSQL_RES* replacement = fake_mysql::MakeResult({{"a", "b"}, {"c", "d"}});
    {
        MySqlResult original(raw);
        MySqlResult other(replacement);
        original = std::move(other);
        EXPECT_FALSE(other);
        EXPECT_TRUE(original);
        EXPECT_EQ(original.Get(), replacement);

        MYSQL_ROW row = original.FetchRow();
        ASSERT_NE(row, nullptr);
        EXPECT_STREQ(row[0], "a");
        EXPECT_STREQ(row[1], "b");
        row = original.FetchRow();
        ASSERT_NE(row, nullptr);
        EXPECT_STREQ(row[0], "c");
        EXPECT_STREQ(row[1], "d");
        EXPECT_EQ(original.FetchRow(), nullptr);

        MySqlResult moved(std::move(original));
        EXPECT_FALSE(original);
        EXPECT_TRUE(moved);
        EXPECT_EQ(moved.FetchRow(), nullptr);
    }
    EXPECT_EQ(fake_mysql::LiveResultCount(), 0);
    EXPECT_EQ(fake_mysql::FreeResultCount(), 2);
    EXPECT_EQ(fake_mysql::DoubleFreeResultCount(), 0);
}

// A handle leased across re-Init is closed on return and is not published
// into the replacement pool.
TEST_F(SqlConnPoolTest, ReInitWhileLeasedDropsStaleHandle) {
    ASSERT_TRUE(InitPool(2));
    MYSQL* leased = pool()->GetConn();
    ASSERT_NE(leased, nullptr);

    ASSERT_TRUE(InitPool(2));
    EXPECT_EQ(pool()->GetFreeConnCount(), 2);
    EXPECT_TRUE(fake_mysql::IsLive(leased));

    MYSQL* first = pool()->GetConn();
    MYSQL* second = pool()->GetConn();
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    EXPECT_NE(first, leased);
    EXPECT_NE(second, leased);
    EXPECT_NE(first, second);
    pool()->FreeConn(first);
    pool()->FreeConn(second);
    EXPECT_EQ(pool()->GetFreeConnCount(), 2);

    pool()->FreeConn(leased);
    EXPECT_EQ(pool()->GetFreeConnCount(), 2);
    EXPECT_FALSE(fake_mysql::IsLive(leased));
}

// FreeConn of a handle that is already back in the pool is ignored, so two
// GetConn callers cannot receive the same MYSQL*.
TEST_F(SqlConnPoolTest, DoubleFreeDoesNotAliasHandles) {
    ASSERT_TRUE(InitPool(1));
    MYSQL* handle = pool()->GetConn();
    ASSERT_NE(handle, nullptr);
    pool()->FreeConn(handle);
    pool()->FreeConn(handle);

    EXPECT_EQ(pool()->GetFreeConnCount(), 1);

    MYSQL* first = pool()->GetConn();
    ASSERT_NE(first, nullptr);

    std::atomic<bool> entered{false};
    auto second = std::async(std::launch::async, [&] {
        entered.store(true);
        return pool()->GetConn();
    });
    const auto entered_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while(!entered.load() && std::chrono::steady_clock::now() < entered_deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    ASSERT_TRUE(entered.load());
    const auto status = second.wait_for(std::chrono::milliseconds(200));
    EXPECT_EQ(status, std::future_status::timeout);

    if(status == std::future_status::ready) {
        MYSQL* other = second.get();
        EXPECT_NE(other, first);
        std::set<MYSQL*> unique{first};
        if(other != nullptr) {
            unique.insert(other);
        }
        for(MYSQL* item : unique) {
            pool()->FreeConn(item);
        }
    } else {
        pool()->FreeConn(first);
        ASSERT_EQ(second.wait_for(std::chrono::seconds(2)), std::future_status::ready);
        MYSQL* other = second.get();
        if(other != nullptr) {
            pool()->FreeConn(other);
        }
    }
}

// ClosePool must wake GetConn waiters. They observe a closed pool (nullptr)
// instead of blocking forever. The check runs in a child so a regression
// that hangs cannot stick the suite.
TEST_F(SqlConnPoolTest, ClosePoolUnblocksWaitingGetConn) {
    const pid_t pid = ::fork();
    ASSERT_NE(pid, -1);
    if(pid == 0) {
        ::alarm(4);
        fake_mysql::Reset();
        SqlConnPool* sql_pool = SqlConnPool::Instance();
        sql_pool->ClosePool();
        if(!sql_pool->Init("127.0.0.1", 3306, "user", "pwd", "db", 1)) {
            _exit(2);
        }
        MYSQL* held = sql_pool->GetConn();
        if(held == nullptr) {
            _exit(3);
        }

        std::atomic<int> phase{0};
        std::thread waiter([&] {
            phase.store(1);
            MYSQL* handle = sql_pool->GetConn();
            if(handle != nullptr) {
                sql_pool->FreeConn(handle);
                phase.store(3);
                return;
            }
            phase.store(2);
        });

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        while(phase.load() == 0 && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        if(phase.load() != 1) {
            waiter.detach();
            _exit(5);
        }

        sql_pool->ClosePool();
        const auto wake_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        while(phase.load() == 1 && std::chrono::steady_clock::now() < wake_deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        if(phase.load() == 2) {
            waiter.join();
            sql_pool->FreeConn(held);
            _exit(0);
        }
        waiter.detach();
        _exit(4);
    }

    int status = 0;
    bool finished = false;
    const auto start = std::chrono::steady_clock::now();
    while(std::chrono::steady_clock::now() - start < std::chrono::seconds(5)) {
        const pid_t result = ::waitpid(pid, &status, WNOHANG);
        if(result == pid) {
            finished = true;
            break;
        }
        if(result < 0) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    if(!finished) {
        ::kill(pid, SIGKILL);
        ::waitpid(pid, &status, 0);
        FAIL() << "GetConn stayed blocked after ClosePool; killed child " << pid;
        return;
    }
    if(WIFEXITED(status) && WEXITSTATUS(status) == 0) {
        SUCCEED();
        return;
    }
    if(WIFEXITED(status)) {
        FAIL() << "child exited " << WEXITSTATUS(status)
               << " (4 means ClosePool did not unblock GetConn)";
        return;
    }
    FAIL() << "child status " << status;
}
