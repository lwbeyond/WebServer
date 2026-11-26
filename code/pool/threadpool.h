

#ifndef THREADPOOL_H
#define THREADPOOL_H

#include <condition_variable>
#include <cstdio>
#include <exception>
#include <functional>
#include <mutex>
#include <queue>
#include <thread>
#include <utility>
#include <vector>

class ThreadPool {
public:
    explicit ThreadPool(size_t threadCount = 8) {
        if(threadCount == 0) {
            threadCount = 1;
        }
        workers_.reserve(threadCount);
        for(size_t i = 0; i < threadCount; i++) {
            workers_.emplace_back([this] {
                RunWorker_();
            });
        }
    }

    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    ThreadPool(ThreadPool&&) = delete;
    ThreadPool& operator=(ThreadPool&&) = delete;
    
    ~ThreadPool() {
        Stop_();
    }

    template<class F>
    bool Submit(F&& task) {
        {
            std::lock_guard<std::mutex> locker(mtx_);
            if(isClosed_) {
                return false;
            }
            tasks_.emplace(std::forward<F>(task));
        }
        cond_.notify_one();
        return true;
    }

    template<class F>
    bool AddTask(F&& task) {
        return Submit(std::forward<F>(task));
    }

private:
    void RunWorker_() {
        while(true) {
            std::function<void()> task;
            {
                std::unique_lock<std::mutex> locker(mtx_);
                cond_.wait(locker, [this] {
                    return isClosed_ || !tasks_.empty();
                });
                if(tasks_.empty()) {
                    return;
                }
                task = std::move(tasks_.front());
                tasks_.pop();
            }

            try {
                task();
            } catch(const std::exception& ex) {
                std::fprintf(stderr, "ThreadPool task threw: %s\n", ex.what());
            } catch(...) {
                std::fprintf(stderr, "ThreadPool task threw an unknown exception\n");
            }
        }
    }

    void Stop_() {
        {
            std::lock_guard<std::mutex> locker(mtx_);
            isClosed_ = true;
        }
        cond_.notify_all();
        for(auto& worker : workers_) {
            if(worker.joinable()) {
                worker.join();
            }
        }
    }

    std::mutex mtx_;
    std::condition_variable cond_;
    bool isClosed_ = false;
    std::queue<std::function<void()>> tasks_;
    std::vector<std::thread> workers_;
};


#endif //THREADPOOL_H
