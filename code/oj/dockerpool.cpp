/*
 * Docker container pool for OJ execution.
 */
#include "dockerpool.h"

#include "../log/log.h"

DockerPool::DockerPool() : inited_(false) {}

DockerPool& DockerPool::Instance() {
    static DockerPool pool;
    return pool;
}

void DockerPool::Init(const std::vector<std::string>& containerIds) {
    std::lock_guard<std::mutex> lock(mtx_);
    while(!ids_.empty()) {
        ids_.pop();
    }
    for(const auto& id : containerIds) {
        if(!id.empty()) {
            ids_.push(id);
        }
    }
    inited_ = !ids_.empty();
    cv_.notify_all();
    LOG_INFO("DockerPool init, size=%zu", ids_.size());
}

std::string DockerPool::Acquire() {
    std::unique_lock<std::mutex> lock(mtx_);
    cv_.wait(lock, [this] {
        return !inited_ || !ids_.empty();
    });
    if(!inited_ || ids_.empty()) {
        return "";
    }
    std::string id = ids_.front();
    ids_.pop();
    return id;
}

void DockerPool::Release(const std::string& id) {
    if(id.empty()) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(mtx_);
        if(!inited_) {
            return;
        }
        ids_.push(id);
    }
    cv_.notify_one();
}

bool DockerPool::IsReady() const {
    std::lock_guard<std::mutex> lock(mtx_);
    return inited_;
}
