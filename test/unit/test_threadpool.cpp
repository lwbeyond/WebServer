#include "pool/threadpool.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <stdexcept>
#include <thread>
#include <vector>

#include <sys/wait.h>
#include <unistd.h>

TEST(ThreadPoolTest, RunsAllTasks) {
    ThreadPool pool(4);
    std::atomic<int> done{0};
    for(int i = 0; i < 40; ++i) {
        ASSERT_TRUE(pool.Submit([&done] { done.fetch_add(1, std::memory_order_relaxed); }));
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while(done.load(std::memory_order_relaxed) != 40 &&
          std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    EXPECT_EQ(done.load(), 40);
}

TEST(ThreadPoolTest, DestructorDrainsQueuedTasks) {
    std::atomic<int> done{0};
    {
        ThreadPool pool(2);
        for(int i = 0; i < 8; ++i) {
            ASSERT_TRUE(pool.Submit([&done] {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                done.fetch_add(1, std::memory_order_relaxed);
            }));
        }
    }
    EXPECT_EQ(done.load(), 8);
}

TEST(ThreadPoolTest, SubmitFromManyThreads) {
    ThreadPool pool(4);
    constexpr int kThreads = 8;
    constexpr int kEach = 50;
    std::atomic<int> done{0};
    std::vector<std::thread> producers;
    producers.reserve(kThreads);
    for(int t = 0; t < kThreads; ++t) {
        producers.emplace_back([&] {
            for(int i = 0; i < kEach; ++i) {
                if(!pool.Submit([&done] { done.fetch_add(1, std::memory_order_relaxed); })) {
                    done.fetch_add(100000, std::memory_order_relaxed);
                }
            }
        });
    }
    for(std::thread& producer : producers) {
        producer.join();
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while(done.load(std::memory_order_relaxed) < kThreads * kEach &&
          std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    EXPECT_EQ(done.load(), kThreads * kEach);
}

// A task exception must not escape the worker. Later tasks still run.
// The check is a child process so a regression that calls std::terminate
// cannot take down the suite.
TEST(ThreadPoolTest, TaskExceptionDoesNotKillWorkers) {
    const pid_t pid = ::fork();
    ASSERT_NE(pid, -1);
    if(pid == 0) {
        ::alarm(3);
        std::atomic<int> ran{0};
        {
            ThreadPool pool(2);
            pool.Submit([] { throw std::runtime_error("boom"); });
            pool.Submit([&ran] { ran.store(1, std::memory_order_relaxed); });
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
            while(ran.load(std::memory_order_relaxed) == 0 &&
                  std::chrono::steady_clock::now() < deadline) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            if(ran.load(std::memory_order_relaxed) != 1) {
                _exit(4);
            }
        }
        _exit(0);
    }

    int status = 0;
    bool finished = false;
    const auto start = std::chrono::steady_clock::now();
    while(std::chrono::steady_clock::now() - start < std::chrono::seconds(4)) {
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
        FAIL() << "worker did not finish after a throwing task; killed child " << pid;
        return;
    }
    if(WIFEXITED(status) && WEXITSTATUS(status) == 0) {
        SUCCEED();
        return;
    }
    if(WIFSIGNALED(status)) {
        FAIL() << "child died from signal " << WTERMSIG(status)
               << " (an escaping task calls std::terminate)";
        return;
    }
    FAIL() << "child status " << status;
}

// A pool constructed with zero workers still runs submitted tasks.
TEST(ThreadPoolTest, ZeroWorkersStillRunTasks) {
    ThreadPool pool(0);
    std::atomic<int> ran{0};
    ASSERT_TRUE(pool.Submit([&ran] { ran.store(1, std::memory_order_relaxed); }));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while(ran.load(std::memory_order_relaxed) == 0 &&
          std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    EXPECT_EQ(ran.load(), 1);
}
