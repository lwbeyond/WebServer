
#ifndef SQLCONNPOOL_H
#define SQLCONNPOOL_H

#include <mysql/mysql.h>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <queue>
#include <unordered_map>

#include "../log/log.h"

class SqlConnPool {
public:
    static SqlConnPool *Instance();

    MYSQL *GetConn();
    void FreeConn(MYSQL * conn);
    int GetFreeConnCount();

    bool Init(const char* host, int port,
              const char* user,const char* pwd,
              const char* dbName, int connSize);
    void ClosePool();

private:
    SqlConnPool();
    ~SqlConnPool();

    int MAX_CONN_;
    int useCount_;
    int freeCount_;
    bool isClosed_;
    // Bumped on every Init so a handle leased from the previous pool is not
    // returned into the replacement pool.
    uint64_t generation_;

    std::queue<MYSQL *> connQue_;
    // Checked-out handles and the generation that lent them.
    std::unordered_map<MYSQL*, uint64_t> lent_;
    std::mutex mtx_;
    std::condition_variable cv_;
};


#endif // SQLCONNPOOL_H
