/*
 * Docker container pool for OJ execution.
 */
#ifndef DOCKERPOOL_H
#define DOCKERPOOL_H

#include <condition_variable>
#include <mutex>
#include <queue>
#include <string>
#include <vector>

class DockerPool {
public:
    static DockerPool& Instance();

    void Init(const std::vector<std::string>& containerIds);
    std::string Acquire();
    void Release(const std::string& id);
    bool IsReady() const;

private:
    DockerPool();

    std::queue<std::string> ids_;
    mutable std::mutex mtx_;
    std::condition_variable cv_;
    bool inited_;
};

#endif
