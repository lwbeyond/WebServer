
#ifndef SQLCONNRAII_H
#define SQLCONNRAII_H

#include <utility>

#include "sqlconnpool.h"

class SqlConnLease {
public:
    explicit SqlConnLease(SqlConnPool* connpool = SqlConnPool::Instance())
        : sql_(nullptr), connpool_(connpool) {
        if(connpool_) {
            sql_ = connpool_->GetConn();
        }
    }

    ~SqlConnLease() {
        Reset();
    }

    SqlConnLease(const SqlConnLease&) = delete;
    SqlConnLease& operator=(const SqlConnLease&) = delete;

    SqlConnLease(SqlConnLease&& other) noexcept
        : sql_(std::exchange(other.sql_, nullptr)),
          connpool_(std::exchange(other.connpool_, nullptr)) {}

    SqlConnLease& operator=(SqlConnLease&& other) noexcept {
        if(this != &other) {
            Reset();
            sql_ = std::exchange(other.sql_, nullptr);
            connpool_ = std::exchange(other.connpool_, nullptr);
        }
        return *this;
    }

    MYSQL* Get() const {
        return sql_;
    }

    explicit operator bool() const {
        return sql_ != nullptr;
    }

private:
    void Reset() {
        if(sql_ && connpool_) {
            connpool_->FreeConn(sql_);
        }
        sql_ = nullptr;
        connpool_ = nullptr;
    }

    MYSQL* sql_;
    SqlConnPool* connpool_;
};

class MySqlResult {
public:
    explicit MySqlResult(MYSQL_RES* result = nullptr) : result_(result) {}

    ~MySqlResult() {
        Reset();
    }

    MySqlResult(const MySqlResult&) = delete;
    MySqlResult& operator=(const MySqlResult&) = delete;

    MySqlResult(MySqlResult&& other) noexcept
        : result_(std::exchange(other.result_, nullptr)) {}

    MySqlResult& operator=(MySqlResult&& other) noexcept {
        if(this != &other) {
            Reset();
            result_ = std::exchange(other.result_, nullptr);
        }
        return *this;
    }

    MYSQL_RES* Get() const {
        return result_;
    }

    MYSQL_ROW FetchRow() const {
        return result_ ? mysql_fetch_row(result_) : nullptr;
    }

    explicit operator bool() const {
        return result_ != nullptr;
    }

private:
    void Reset() {
        if(result_) {
            mysql_free_result(result_);
            result_ = nullptr;
        }
    }

    MYSQL_RES* result_;
};

#endif //SQLCONNRAII_H
