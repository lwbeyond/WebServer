
#ifndef HTTP_CONN_H
#define HTTP_CONN_H

#include <sys/types.h>
#include <sys/uio.h>     // readv/writev
#include <arpa/inet.h>   // sockaddr_in
#include <stdlib.h>      // atoi()
#include <errno.h>

#include <atomic>
#include <cstdint>

#include "../log/log.h"
#include "../pool/sqlconnRAII.h"
#include "../buffer/buffer.h"
#include "httprequest.h"
#include "httpresponse.h"
#include "router.h"

class HttpConn {
public:
    HttpConn();

    ~HttpConn();

    void init(int sockFd, const sockaddr_in& addr);

    ssize_t read(int* saveErrno);

    ssize_t write(int* saveErrno);

    void Close();

    void EnterFlight();
    void LeaveFlight();
    int InFlight() const;
    uint64_t Generation() const;
    void RequestClose();
    bool CloseRequested() const;
    bool IsClosed() const;

    int GetFd() const;

    int GetPort() const;

    const char* GetIP() const;
    
    sockaddr_in GetAddr() const;
    
    bool process();

    size_t ToWriteBytes() {
        return iov_[0].iov_len + iov_[1].iov_len;
    }

    bool IsKeepAlive() const {
        return request_.IsKeepAlive();
    }

    static bool isET;
    static const char* srcDir;
    static std::atomic<int> userCount;
    static void SetRouter(const Router* router);
    
private:
   
    int fd_;
    struct  sockaddr_in addr_;

    std::atomic<bool> isClose_{true};
    std::atomic<int> inflight_{0};
    std::atomic<uint64_t> generation_{0};
    std::atomic<bool> closeRequested_{false};
    
    int iovCnt_;
    struct iovec iov_[2];
    
    Buffer readBuff_; // 读缓冲区
    Buffer writeBuff_; // 写缓冲区

    HttpRequest request_;
    HttpResponse response_;
    static const Router* router_;
};


#endif //HTTP_CONN_H