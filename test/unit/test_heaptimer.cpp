#include "timer/heaptimer.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <limits>
#include <random>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;

class TimerModel {
public:
    void Add(int id, long long rank) { items_[id] = rank; }

    void SetRank(int id, long long rank) {
        auto it = items_.find(id);
        if(it != items_.end()) {
            it->second = rank;
        }
    }

    bool Contains(int id) const { return items_.count(id) != 0; }

    bool DoWork(int id) {
        auto it = items_.find(id);
        if(it == items_.end()) {
            return false;
        }
        items_.erase(it);
        fired_.push_back(id);
        return true;
    }

    void Pop() {
        if(!items_.empty()) {
            items_.erase(MinId());
        }
    }

    void Clear() { items_.clear(); }

    void Tick() {
        while(!items_.empty()) {
            const int id = MinId();
            if(items_[id] > 0) {
                break;
            }
            items_.erase(id);
            fired_.push_back(id);
        }
    }

    bool empty() const { return items_.empty(); }

    long long MinRank() const { return items_.at(MinId()); }

    const std::vector<int>& fired() const { return fired_; }

private:
    int MinId() const {
        auto it = std::min_element(items_.begin(), items_.end(),
            [](const auto& a, const auto& b) { return a.second < b.second; });
        return it->first;
    }

    std::unordered_map<int, long long> items_;
    std::vector<int> fired_;
};

} // namespace

TEST(HeapTimerTest, EmptyNextTimeoutIsNegativeOne) {
    HeapTimer timer;
    EXPECT_EQ(timer.NextTimeout(), -1);
    timer.Tick();
    EXPECT_EQ(timer.NextTimeout(), -1);
}

TEST(HeapTimerTest, FiresInExpiryOrder) {
    constexpr int kCount = 30;
    std::vector<int> timeouts;
    timeouts.reserve(kCount);
    for(int i = 0; i < kCount; ++i) {
        timeouts.push_back(-1000 * (i + 1));
    }
    std::mt19937 rng(7);
    std::shuffle(timeouts.begin(), timeouts.end(), rng);

    HeapTimer timer;
    std::vector<int> fired;
    std::vector<std::pair<int, int>> expected;
    for(int id = 0; id < kCount; ++id) {
        const int timeout = timeouts[id];
        expected.push_back({timeout, id});
        timer.Add(id, std::chrono::milliseconds(timeout), [&fired, id] {
            fired.push_back(id);
        });
    }
    timer.Add(1000, std::chrono::milliseconds(60000), [&fired] { fired.push_back(1000); });

    std::sort(expected.begin(), expected.end());
    timer.Tick();
    ASSERT_EQ(fired.size(), expected.size());
    for(size_t i = 0; i < expected.size(); ++i) {
        EXPECT_EQ(fired[i], expected[i].second) << "index " << i;
    }
    EXPECT_GT(timer.NextTimeout(), 50000);
}

TEST(HeapTimerTest, TickFiresOnlyExpired) {
    HeapTimer timer;
    std::vector<int> fired;
    timer.Add(1, std::chrono::milliseconds(50000), [&fired] { fired.push_back(1); });
    timer.Add(2, std::chrono::milliseconds(-2000), [&fired] { fired.push_back(2); });
    timer.Add(3, std::chrono::milliseconds(80000), [&fired] { fired.push_back(3); });
    timer.Tick();
    EXPECT_EQ(fired, (std::vector<int>{2}));
    const int next = timer.NextTimeout();
    EXPECT_GT(next, 40000);
    EXPECT_LE(next, 50000);
    EXPECT_EQ(fired, (std::vector<int>{2}));
}

TEST(HeapTimerTest, AddExistingUpdatesExpiryAndCallback) {
    HeapTimer timer;
    int which = 0;
    timer.Add(1, std::chrono::milliseconds(5000), [&which] { which = 1; });
    timer.Add(2, std::chrono::milliseconds(9000), [&which] { which = 2; });

    timer.Add(1, std::chrono::milliseconds(15000), [&which] { which = 3; });
    int next = timer.NextTimeout();
    EXPECT_EQ(which, 0);
    EXPECT_GT(next, 8000);
    EXPECT_LE(next, 9000);

    timer.Add(2, std::chrono::milliseconds(-5000), [&which] { which = 4; });
    next = timer.NextTimeout();
    EXPECT_EQ(which, 4);
    EXPECT_GT(next, 10000);
    EXPECT_LE(next, 15000);
}

TEST(HeapTimerTest, AdjustLaterPreservesOrder) {
    HeapTimer timer;
    std::vector<int> fired;
    timer.Add(1, std::chrono::milliseconds(4000), [&fired] { fired.push_back(1); });
    timer.Add(2, std::chrono::milliseconds(8000), [&fired] { fired.push_back(2); });
    timer.Add(3, std::chrono::milliseconds(12000), [&fired] { fired.push_back(3); });

    timer.Adjust(1, std::chrono::milliseconds(20000));
    const int next = timer.NextTimeout();
    EXPECT_TRUE(fired.empty());
    EXPECT_GT(next, 7000);
    EXPECT_LE(next, 8000);
}

// Adjust to an earlier deadline must move the node toward the root.
TEST(HeapTimerTest, AdjustEarlierRestoresHeapOrder) {
    HeapTimer timer;
    std::vector<int> fired;
    timer.Add(1, std::chrono::milliseconds(5000), [&fired] { fired.push_back(1); });
    timer.Add(2, std::chrono::milliseconds(8000), [&fired] { fired.push_back(2); });
    timer.Add(3, std::chrono::milliseconds(9000), [&fired] { fired.push_back(3); });

    timer.Adjust(2, std::chrono::milliseconds(-100));
    timer.Tick();
    EXPECT_EQ(fired, (std::vector<int>{2}));
    EXPECT_GT(timer.NextTimeout(), 4000);
}

TEST(HeapTimerTest, AdjustAndDoWorkUnknownIdAreNoOps) {
    HeapTimer timer;
    int fired = 0;
    timer.Adjust(42, std::chrono::milliseconds(10));
    timer.DoWork(42);
    timer.Add(1, std::chrono::milliseconds(60000), [&fired] { fired++; });
    timer.Adjust(99, std::chrono::milliseconds(1));
    timer.DoWork(98);
    timer.Tick();
    EXPECT_EQ(fired, 0);
    EXPECT_GT(timer.NextTimeout(), 50000);
}

TEST(HeapTimerTest, DoWorkRunsCallbackAndRemoves) {
    HeapTimer timer;
    std::vector<int> fired;
    timer.Add(1, std::chrono::milliseconds(60000), [&fired] { fired.push_back(1); });
    timer.Add(2, std::chrono::milliseconds(-1000), [&fired] { fired.push_back(2); });
    timer.DoWork(1);
    EXPECT_EQ(fired, (std::vector<int>{1}));
    timer.Tick();
    EXPECT_EQ(fired, (std::vector<int>{1, 2}));
    EXPECT_EQ(timer.NextTimeout(), -1);
    timer.DoWork(1);
    EXPECT_EQ(fired, (std::vector<int>{1, 2}));
}

TEST(HeapTimerTest, DoWorkCallbackCanReaddSameId) {
    HeapTimer timer;
    int seen = 0;
    timer.Add(1, std::chrono::milliseconds(60000), [&] {
        seen += 1;
        if(seen == 1) {
            timer.Add(1, std::chrono::milliseconds(60000), [&seen] { seen += 10; });
        }
    });
    timer.DoWork(1);
    EXPECT_EQ(seen, 1);
    EXPECT_GT(timer.NextTimeout(), 50000);
    EXPECT_EQ(seen, 1);

    timer.DoWork(1);
    EXPECT_EQ(seen, 11);
    EXPECT_EQ(timer.NextTimeout(), -1);
}

TEST(HeapTimerTest, TickCallbackCanAddAndDoWorkOtherTimers) {
    HeapTimer timer;
    std::vector<int> fired;
    timer.Add(1, std::chrono::milliseconds(-5000), [&] {
        fired.push_back(1);
        timer.Add(3, std::chrono::milliseconds(-1000), [&fired] { fired.push_back(3); });
        timer.DoWork(2);
    });
    timer.Add(2, std::chrono::milliseconds(60000), [&fired] { fired.push_back(2); });

    timer.Tick();
    EXPECT_EQ(fired, (std::vector<int>{1, 2, 3}));
    EXPECT_EQ(timer.NextTimeout(), -1);
}

TEST(HeapTimerTest, ClearDropsPendingTimers) {
    HeapTimer timer;
    int fired = 0;
    timer.Add(1, std::chrono::milliseconds(-1), [&fired] { fired++; });
    timer.Add(2, std::chrono::milliseconds(1000), [&fired] { fired++; });
    timer.Add(3, std::chrono::milliseconds(-50), [&fired] { fired++; });
    timer.Clear();
    timer.Tick();
    timer.DoWork(1);
    EXPECT_EQ(fired, 0);
    EXPECT_EQ(timer.NextTimeout(), -1);
}

TEST(HeapTimerTest, PopRemovesRootWithoutCallback) {
    HeapTimer timer;
    std::vector<int> fired;
    timer.Add(1, std::chrono::milliseconds(-3000), [&fired] { fired.push_back(1); });
    timer.Add(2, std::chrono::milliseconds(-1000), [&fired] { fired.push_back(2); });
    timer.Add(3, std::chrono::milliseconds(50000), [&fired] { fired.push_back(3); });

    timer.Pop();
    EXPECT_TRUE(fired.empty());
    timer.Tick();
    EXPECT_EQ(fired, (std::vector<int>{2}));
    EXPECT_GT(timer.NextTimeout(), 40000);
}

TEST(HeapTimerTest, RandomOpsMatchReferenceModel) {
    constexpr int kIds = 12;
    constexpr int kSteps = 250;
    std::mt19937 rng(20260325);
    std::uniform_int_distribution<int> id_dist(0, kIds - 1);
    std::uniform_int_distribution<int> op_dist(0, 99);

    HeapTimer timer;
    TimerModel model;
    std::vector<int> actual;
    long long next_past = 0;
    long long next_future = 300000;

    auto sync = [&](int step) {
        model.Tick();
        const int next = timer.NextTimeout();
        ASSERT_EQ(actual, model.fired()) << "step " << step;
        if(model.empty()) {
            EXPECT_EQ(next, -1) << "step " << step;
        } else {
            const long long rank = model.MinRank();
            EXPECT_GE(next, rank - 15000) << "step " << step;
            EXPECT_LE(next, rank + 5) << "step " << step;
        }
    };

    for(int step = 0; step < kSteps; ++step) {
        const int op = op_dist(rng);
        const int id = id_dist(rng);
        if(op < 45) {
            const bool earlier = (rng() % 2) == 0;
            const long long rank = earlier ? (next_past -= 10000) : (next_future += 10000);
            timer.Add(id, std::chrono::milliseconds(rank), [&actual, id] {
                actual.push_back(id);
            });
            model.Add(id, rank);
        } else if(op < 70) {
            if(model.Contains(id)) {
                const bool earlier = (rng() % 2) == 0;
                const long long rank = earlier ? (next_past -= 10000) : (next_future += 10000);
                timer.Adjust(id, std::chrono::milliseconds(rank));
                model.SetRank(id, rank);
            } else {
                timer.Adjust(id, std::chrono::milliseconds(5000));
            }
        } else if(op < 85) {
            timer.DoWork(id);
            model.DoWork(id);
        } else if(op < 95) {
            if(!model.empty()) {
                timer.Pop();
                model.Pop();
            }
        } else {
            timer.Clear();
            model.Clear();
        }
        sync(step);
    }
}

TEST(HeapTimerTest, ZeroAndNegativeTimeoutFireImmediately) {
    HeapTimer timer;
    std::vector<int> fired;
    timer.Add(1, std::chrono::milliseconds(0), [&fired] { fired.push_back(1); });
    timer.Add(2, std::chrono::milliseconds(-5000), [&fired] { fired.push_back(2); });
    timer.Add(3, std::chrono::milliseconds(-1), [&fired] { fired.push_back(3); });
    const int next = timer.NextTimeout();
    EXPECT_EQ(fired, (std::vector<int>{2, 3, 1}));
    EXPECT_EQ(next, -1);
}

TEST(HeapTimerTest, ReplacingTimerIdSuppressesOldCallback) {
    // WebServer uses the fd as the timer id. Add() of an existing id must
    // drop the previous callback so a reused fd is not closed by the old one.
    HeapTimer timer;
    int old_fires = 0;
    int new_fires = 0;
    timer.Add(5, std::chrono::milliseconds(-1000), [&old_fires] { old_fires++; });
    timer.Add(5, std::chrono::milliseconds(60000), [&new_fires] { new_fires++; });
    timer.Tick();
    EXPECT_EQ(old_fires, 0);
    EXPECT_EQ(new_fires, 0);
    EXPECT_GT(timer.NextTimeout(), 50000);
}

// A delay past INT_MAX milliseconds stays a future wait hint.
TEST(HeapTimerTest, NextTimeoutKeepsLargeDelay) {
    const auto delay = std::chrono::milliseconds(
        static_cast<std::int64_t>(std::numeric_limits<int>::max()) + 100000);
    HeapTimer timer;
    bool fired = false;
    timer.Add(1, delay, [&fired] { fired = true; });
    const int next = timer.NextTimeout();
    EXPECT_FALSE(fired);
    EXPECT_GT(next, 60000);
}

TEST(HeapTimerTest, CancelRemovesWithoutCallback) {
    HeapTimer timer;
    std::vector<int> fired;
    timer.Add(1, std::chrono::milliseconds(-1000), [&fired] { fired.push_back(1); });
    timer.Add(2, std::chrono::milliseconds(-500), [&fired] { fired.push_back(2); });
    timer.Add(3, std::chrono::milliseconds(60000), [&fired] { fired.push_back(3); });

    timer.Cancel(1);
    timer.Cancel(1);
    timer.Cancel(99);
    timer.Tick();
    EXPECT_EQ(fired, (std::vector<int>{2}));

    timer.Cancel(3);
    EXPECT_EQ(fired, (std::vector<int>{2}));
    EXPECT_EQ(timer.NextTimeout(), -1);
}

TEST(HeapTimerTest, CancelFromAnotherThreadDoesNotFire) {
    HeapTimer timer;
    std::atomic<int> fired{0};
    timer.Add(1, std::chrono::milliseconds(-1000), [&fired] {
        fired.fetch_add(1, std::memory_order_relaxed);
    });
    timer.Add(2, std::chrono::milliseconds(60000), [&fired] {
        fired.fetch_add(1, std::memory_order_relaxed);
    });

    std::thread canceller([&timer] {
        timer.Cancel(1);
        timer.Cancel(2);
    });
    canceller.join();
    timer.Tick();
    EXPECT_EQ(fired.load(), 0);
    EXPECT_EQ(timer.NextTimeout(), -1);
}

#ifndef NDEBUG
TEST(HeapTimerDeathTest, NegativeIdAssert) {
    EXPECT_DEATH(
        {
            HeapTimer timer;
            timer.Add(-1, std::chrono::milliseconds(10), [] {});
        },
        "id >= 0");
}
#else
TEST(HeapTimerTest, NegativeIdAssert) {
    GTEST_SKIP() << "negative id is enforced by assert, which is compiled out";
}
#endif
