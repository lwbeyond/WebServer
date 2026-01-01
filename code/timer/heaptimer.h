
#ifndef HEAP_TIMER_H
#define HEAP_TIMER_H

#include <algorithm>
#include <cassert>
#include <chrono>
#include <functional>
#include <unordered_map>
#include <vector>

using TimeoutCallBack = std::function<void()>;
using Clock = std::chrono::steady_clock;
using MS = std::chrono::milliseconds;
using TimeStamp = Clock::time_point;

struct TimerNode {
    int id;
    TimeStamp expires;
    TimeoutCallBack cb;
    bool operator<(const TimerNode& t) const {
        return expires < t.expires;
    }
};
class HeapTimer {
public:
    HeapTimer() { heap_.reserve(64); }

    ~HeapTimer() { Clear(); }
    
    void Adjust(int id, MS timeout);

    void Add(int id, MS timeout, TimeoutCallBack cb);

    void DoWork(int id);

    void Clear();

    void Tick();

    void Pop();

    int NextTimeout();

    void adjust(int id, int timeout) { Adjust(id, MS(timeout)); }
    void add(int id, int timeout, const TimeoutCallBack& cb) { Add(id, MS(timeout), cb); }
    void doWork(int id) { DoWork(id); }
    void clear() { Clear(); }
    void tick() { Tick(); }
    void pop() { Pop(); }
    int GetNextTick() { return NextTimeout(); }

private:
    void del_(size_t i);
    
    void siftup_(size_t i);

    bool siftdown_(size_t index, size_t n);

    void SwapNode_(size_t i, size_t j);

    std::vector<TimerNode> heap_;

    std::unordered_map<int, size_t> ref_;
};

#endif //HEAP_TIMER_H
