#include "oj/dockerpool.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <future>
#include <thread>

namespace {

class DockerPoolTest : public ::testing::Test {
protected:
    void TearDown() override {
        DockerPool::Instance().Init({});
    }
};

} // namespace

TEST_F(DockerPoolTest, AcquireBeforeInitReturnsEmpty) {
    DockerPool::Instance().Init({});
    EXPECT_FALSE(DockerPool::Instance().IsReady());
    EXPECT_EQ(DockerPool::Instance().Acquire(), "");
}

TEST_F(DockerPoolTest, ReleaseWakesWaitingAcquire) {
    DockerPool& pool = DockerPool::Instance();
    pool.Init({"box"});
    const std::string held = pool.Acquire();
    ASSERT_EQ(held, "box");

    std::atomic<bool> entered{false};
    auto waiter = std::async(std::launch::async, [&] {
        entered.store(true);
        return pool.Acquire();
    });
    const auto enteredDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while(!entered.load() && std::chrono::steady_clock::now() < enteredDeadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    ASSERT_TRUE(entered.load());
    EXPECT_EQ(waiter.wait_for(std::chrono::milliseconds(200)), std::future_status::timeout);

    pool.Release(held);
    ASSERT_EQ(waiter.wait_for(std::chrono::seconds(1)), std::future_status::ready);
    EXPECT_EQ(waiter.get(), held);
}

TEST_F(DockerPoolTest, ClosedPoolUnblocksAcquire) {
    DockerPool& pool = DockerPool::Instance();
    pool.Init({"box"});
    ASSERT_EQ(pool.Acquire(), "box");

    std::atomic<bool> entered{false};
    auto waiter = std::async(std::launch::async, [&] {
        entered.store(true);
        return pool.Acquire();
    });
    const auto enteredDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while(!entered.load() && std::chrono::steady_clock::now() < enteredDeadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    ASSERT_TRUE(entered.load());
    std::this_thread::sleep_for(std::chrono::milliseconds(50));

    pool.Init({});
    ASSERT_EQ(waiter.wait_for(std::chrono::seconds(1)), std::future_status::ready);
    EXPECT_EQ(waiter.get(), "");
    EXPECT_FALSE(pool.IsReady());
    EXPECT_EQ(pool.Acquire(), "");
}
