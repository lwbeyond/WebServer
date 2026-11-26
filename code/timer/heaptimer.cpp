
#include "heaptimer.h"

#include <cstdint>
#include <limits>
#include <utility>

void HeapTimer::siftup_(size_t i) {
    assert(i < heap_.size());
    while(i > 0) {
        size_t j = (i - 1) / 2;
        if(heap_[j] < heap_[i]) { break; }
        SwapNode_(i, j);
        i = j;
    }
}

void HeapTimer::SwapNode_(size_t i, size_t j) {
    assert(i < heap_.size());
    assert(j < heap_.size());
    std::swap(heap_[i], heap_[j]);
    ref_[heap_[i].id] = i;
    ref_[heap_[j].id] = j;
} 

bool HeapTimer::siftdown_(size_t index, size_t n) {
    assert(index < heap_.size());
    assert(n <= heap_.size());
    size_t i = index;
    size_t j = i * 2 + 1;
    while(j < n) {
        if(j + 1 < n && heap_[j + 1] < heap_[j]) j++;
        if(heap_[i] < heap_[j]) break;
        SwapNode_(i, j);
        i = j;
        j = i * 2 + 1;
    }
    return i > index;
}

void HeapTimer::Add(int id, MS timeout, TimeoutCallBack cb) {
    std::lock_guard<std::mutex> lock(mtx_);
    assert(id >= 0);
    size_t i;
    if(ref_.count(id) == 0) {
        /* 新节点：堆尾插入，调整堆 */
        i = heap_.size();
        ref_[id] = i;
        heap_.push_back({id, Clock::now() + timeout, std::move(cb)});
        siftup_(i);
    } 
    else {
        /* 已有结点：调整堆 */
        i = ref_[id];
        heap_[i].expires = Clock::now() + timeout;
        heap_[i].cb = std::move(cb);
        if(!siftdown_(i, heap_.size())) {
            siftup_(i);
        }
    }
}

void HeapTimer::DoWork(int id) {
    /* 删除指定id结点，并触发回调函数 */
    TimeoutCallBack cb;
    {
        std::lock_guard<std::mutex> lock(mtx_);
        if(heap_.empty() || ref_.count(id) == 0) {
            return;
        }
        const size_t i = ref_[id];
        TimerNode node = heap_[i];
        del_(i);
        cb = std::move(node.cb);
    }
    if(cb) {
        cb();
    }
}

void HeapTimer::del_(size_t index) {
    /* 删除指定位置的结点 */
    assert(!heap_.empty() && index < heap_.size());
    /* 将要删除的结点换到队尾，然后调整堆 */
    size_t i = index;
    size_t n = heap_.size() - 1;
    assert(i <= n);
    if(i < n) {
        SwapNode_(i, n);
        if(!siftdown_(i, n)) {
            siftup_(i);
        }
    }
    /* 队尾元素删除 */
    ref_.erase(heap_.back().id);
    heap_.pop_back();
}

void HeapTimer::Adjust(int id, MS timeout) {
    /* 调整指定id的结点 */
    std::lock_guard<std::mutex> lock(mtx_);
    if(heap_.empty() || ref_.count(id) == 0) {
        return;
    }
    const size_t i = ref_[id];
    heap_[i].expires = Clock::now() + timeout;
    if(!siftdown_(i, heap_.size())) {
        siftup_(i);
    }
}

void HeapTimer::Cancel(int id) {
    std::lock_guard<std::mutex> lock(mtx_);
    if(heap_.empty() || ref_.count(id) == 0) {
        return;
    }
    del_(ref_[id]);
}

void HeapTimer::Tick() {
    /* 清除超时结点。回调在锁外执行，回调里可以再改堆。 */
    while(true) {
        TimeoutCallBack cb;
        {
            std::lock_guard<std::mutex> lock(mtx_);
            if(heap_.empty()) {
                return;
            }
            if(std::chrono::duration_cast<MS>(heap_.front().expires - Clock::now()).count() > 0) {
                return;
            }
            TimerNode node = heap_.front();
            del_(0);
            cb = std::move(node.cb);
        }
        if(cb) {
            cb();
        }
    }
}

void HeapTimer::Pop() {
    std::lock_guard<std::mutex> lock(mtx_);
    assert(!heap_.empty());
    del_(0);
}

void HeapTimer::Clear() {
    std::lock_guard<std::mutex> lock(mtx_);
    ref_.clear();
    heap_.clear();
}

int HeapTimer::NextTimeout() {
    Tick();
    std::lock_guard<std::mutex> lock(mtx_);
    if(heap_.empty()) {
        return -1;
    }
    const int64_t ms = std::chrono::duration_cast<MS>(
        heap_.front().expires - Clock::now()).count();
    if(ms <= 0) {
        return 0;
    }
    const int64_t cap = std::numeric_limits<int>::max();
    if(ms > cap) {
        return static_cast<int>(cap);
    }
    return static_cast<int>(ms);
}
