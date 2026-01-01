
#include "sqlconnpool.h"

#include <cassert>
#include <cstdio>

SqlConnPool::SqlConnPool() {
    MAX_CONN_ = 0;
    useCount_ = 0;
    freeCount_ = 0;
    isClosed_ = true;
    semInitialized_ = false;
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

    int success = 0;
    for (int i = 0; i < connSize; i++) {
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
        connQue_.push(sql);
        success++;
    }
    MAX_CONN_ = success;
    if(MAX_CONN_ == 0) {
        LOG_ERROR("MySql pool init failed: no connections available.");
        fprintf(stderr, "MySql pool init failed: no connections available.\n");
        isClosed_ = true;
        return false;
    }
    if(sem_init(&semId_, 0, MAX_CONN_) != 0) {
        LOG_ERROR("MySql pool semaphore init failed.");
        fprintf(stderr, "MySql pool semaphore init failed.\n");
        ClosePool();
        return false;
    }
    semInitialized_ = true;
    isClosed_ = false;
    return true;
}

MYSQL* SqlConnPool::GetConn() {
    MYSQL *sql = nullptr;
    if(isClosed_ || MAX_CONN_ == 0) {
        LOG_WARN("SqlConnPool busy!");
        return nullptr;
    }
    if(sem_wait(&semId_) != 0) {
        LOG_ERROR("SqlConnPool sem_wait failed!");
        return nullptr;
    }
    {
        std::lock_guard<std::mutex> locker(mtx_);
        if(connQue_.empty()) {
            sem_post(&semId_);
            LOG_WARN("SqlConnPool busy!");
            return nullptr;
        }
        sql = connQue_.front();
        connQue_.pop();
    }
    return sql;
}

void SqlConnPool::FreeConn(MYSQL* sql) {
    if(!sql) {
        return;
    }
    std::lock_guard<std::mutex> locker(mtx_);
    if(isClosed_) {
        mysql_close(sql);
        return;
    }
    connQue_.push(sql);
    sem_post(&semId_);
}

void SqlConnPool::ClosePool() {
    std::lock_guard<std::mutex> locker(mtx_);
    isClosed_ = true;
    while(!connQue_.empty()) {
        auto item = connQue_.front();
        connQue_.pop();
        if(item) {
            mysql_close(item);
        }
    }
    MAX_CONN_ = 0;
    useCount_ = 0;
    freeCount_ = 0;
    if(semInitialized_) {
        sem_destroy(&semId_);
        semInitialized_ = false;
    }
}

int SqlConnPool::GetFreeConnCount() {
    std::lock_guard<std::mutex> locker(mtx_);
    return connQue_.size();
}

SqlConnPool::~SqlConnPool() {
    ClosePool();
    mysql_library_end();
}
