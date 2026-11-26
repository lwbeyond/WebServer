
#include "sqlconnpool.h"

#include <cassert>
#include <cstdio>
#include <vector>

SqlConnPool::SqlConnPool() {
    MAX_CONN_ = 0;
    useCount_ = 0;
    freeCount_ = 0;
    isClosed_ = true;
    generation_ = 0;
}

SqlConnPool* SqlConnPool::Instance() {
    static SqlConnPool connPool;
    return &connPool;
}

bool SqlConnPool::Init(const char* host, int port,
            const char* user,const char* pwd, const char* dbName,
            int connSize = 10) {
    assert(connSize > 0);
    ClosePool();

    std::vector<MYSQL*> created;
    created.reserve(static_cast<size_t>(connSize > 0 ? connSize : 0));
    for(int i = 0; i < connSize; i++) {
        MYSQL *sql = mysql_init(nullptr);
        if(!sql) {
            LOG_ERROR("MySql init error!");
            fprintf(stderr, "MySql init error!\n");
            continue;
        }
        unsigned int timeout = 3;
        unsigned int protocol = MYSQL_PROTOCOL_TCP;
        mysql_options(sql, MYSQL_OPT_CONNECT_TIMEOUT, &timeout);
        mysql_options(sql, MYSQL_OPT_PROTOCOL, &protocol);
        if(!mysql_real_connect(sql, host, user, pwd, dbName, port, nullptr, 0)) {
            LOG_ERROR("MySql Connect error: %s", mysql_error(sql));
            fprintf(stderr, "MySql Connect error: %s\n", mysql_error(sql));
            mysql_close(sql);
            continue;
        }
        created.push_back(sql);
    }

    std::lock_guard<std::mutex> locker(mtx_);
    ++generation_;
    if(created.empty()) {
        LOG_ERROR("MySql pool init failed: no connections available.");
        fprintf(stderr, "MySql pool init failed: no connections available.\n");
        MAX_CONN_ = 0;
        isClosed_ = true;
        return false;
    }
    for(MYSQL* sql : created) {
        connQue_.push(sql);
    }
    MAX_CONN_ = static_cast<int>(created.size());
    isClosed_ = false;
    cv_.notify_all();
    return true;
}

MYSQL* SqlConnPool::GetConn() {
    std::unique_lock<std::mutex> locker(mtx_);
    if(isClosed_ || MAX_CONN_ == 0) {
        LOG_WARN("SqlConnPool busy!");
        return nullptr;
    }
    cv_.wait(locker, [this] {
        return isClosed_ || !connQue_.empty();
    });
    if(isClosed_ || connQue_.empty()) {
        LOG_WARN("SqlConnPool busy!");
        return nullptr;
    }
    MYSQL* sql = connQue_.front();
    connQue_.pop();
    lent_[sql] = generation_;
    return sql;
}

void SqlConnPool::FreeConn(MYSQL* sql) {
    if(!sql) {
        return;
    }
    std::lock_guard<std::mutex> locker(mtx_);
    auto it = lent_.find(sql);
    if(it == lent_.end()) {
        // Already pooled, or never lent. Pushing it again would hand the
        // same MYSQL* to two callers.
        return;
    }
    const uint64_t gen = it->second;
    lent_.erase(it);
    if(isClosed_ || gen != generation_) {
        mysql_close(sql);
        return;
    }
    connQue_.push(sql);
    cv_.notify_one();
}

void SqlConnPool::ClosePool() {
    std::lock_guard<std::mutex> locker(mtx_);
    isClosed_ = true;
    while(!connQue_.empty()) {
        MYSQL* item = connQue_.front();
        connQue_.pop();
        if(item) {
            mysql_close(item);
        }
    }
    MAX_CONN_ = 0;
    useCount_ = 0;
    freeCount_ = 0;
    // lent_ keeps handles still checked out so FreeConn can close them
    // instead of publishing them into a later pool.
    // Waiters blocked in GetConn re-check isClosed_ and return nullptr.
    // The condition variable outlives the pool, so there is no semaphore
    // to destroy underneath them.
    cv_.notify_all();
}

int SqlConnPool::GetFreeConnCount() {
    std::lock_guard<std::mutex> locker(mtx_);
    return static_cast<int>(connQue_.size());
}

SqlConnPool::~SqlConnPool() {
    ClosePool();
    mysql_library_end();
}
