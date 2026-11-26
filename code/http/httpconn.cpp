
#include "httpconn.h"

#include <algorithm>
#include <cassert>
#include <cctype>
#include <cstdlib>
#include <sstream>

using namespace std;

namespace {

std::string ToLower(std::string value) {
    for(char& ch : value) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return value;
}

bool HasCompleteHttpRequest(const Buffer& buff) {
    const char marker[] = "\r\n\r\n";
    const char* begin = buff.peek();
    const char* end = buff.beginWriteConst();
    const char* headerEnd = std::search(begin, end, marker, marker + 4);
    if(headerEnd == end) {
        return false;
    }

    size_t contentLength = 0;
    std::string headers(begin, headerEnd);
    std::istringstream lines(headers);
    std::string line;
    while(std::getline(lines, line)) {
        if(!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        size_t colon = line.find(':');
        if(colon == std::string::npos) {
            continue;
        }
        std::string name = ToLower(line.substr(0, colon));
        if(name != "content-length") {
            continue;
        }
        const char* value = line.c_str() + colon + 1;
        contentLength = static_cast<size_t>(std::strtoull(value, nullptr, 10));
        break;
    }

    size_t headerBytes = static_cast<size_t>(headerEnd - begin) + 4;
    return buff.readableBytes() >= headerBytes + contentLength;
}

} // namespace

const char* HttpConn::srcDir;
std::atomic<int> HttpConn::userCount;
bool HttpConn::isET;
const Router* HttpConn::router_ = nullptr;

HttpConn::HttpConn() { 
    fd_ = -1;
    addr_ = { 0 };
    isClose_ = true;
};

HttpConn::~HttpConn() { 
    Close(); 
};

void HttpConn::SetRouter(const Router* router) {
    router_ = router;
}

void HttpConn::init(int fd, const sockaddr_in& addr) {
    assert(fd > 0);
    userCount.fetch_add(1, std::memory_order_relaxed);
    addr_ = addr;
    fd_ = fd;
    writeBuff_.retrieveAll();
    readBuff_.retrieveAll();
    closeRequested_.store(false, std::memory_order_relaxed);
    // Bump before publishing the fd so a stale timer callback cannot match.
    generation_.fetch_add(1, std::memory_order_acq_rel);
    isClose_.store(false, std::memory_order_release);
    LOG_INFO("Client[%d](%s:%d) in, userCount:%d", fd_, GetIP(), GetPort(), (int)userCount);
}

void HttpConn::Close() {
    bool expected = false;
    if(!isClose_.compare_exchange_strong(expected, true,
            std::memory_order_acq_rel, std::memory_order_acquire)) {
        return;
    }
    response_.UnmapFile();
    userCount.fetch_sub(1, std::memory_order_relaxed);
    if(fd_ >= 0) {
        close(fd_);
    }
    LOG_INFO("Client[%d](%s:%d) quit, UserCount:%d", fd_, GetIP(), GetPort(), (int)userCount);
}

void HttpConn::EnterFlight() {
    inflight_.fetch_add(1, std::memory_order_acq_rel);
}

void HttpConn::LeaveFlight() {
    inflight_.fetch_sub(1, std::memory_order_acq_rel);
}

int HttpConn::InFlight() const {
    return inflight_.load(std::memory_order_acquire);
}

uint64_t HttpConn::Generation() const {
    return generation_.load(std::memory_order_acquire);
}

void HttpConn::RequestClose() {
    closeRequested_.store(true, std::memory_order_release);
}

bool HttpConn::CloseRequested() const {
    return closeRequested_.load(std::memory_order_acquire);
}

bool HttpConn::IsClosed() const {
    return isClose_.load(std::memory_order_acquire);
}

int HttpConn::GetFd() const {
    return fd_;
};

struct sockaddr_in HttpConn::GetAddr() const {
    return addr_;
}

const char* HttpConn::GetIP() const {
    return inet_ntoa(addr_.sin_addr);
}

int HttpConn::GetPort() const {
    return ntohs(addr_.sin_port);
}

ssize_t HttpConn::read(int* saveErrno) {
    ssize_t len = -1;
    ssize_t total = 0;
    do {
        len = readBuff_.readFd(fd_, saveErrno);
        if(len <= 0) {
            break;
        }
        total += len;
    } while(isET);
    // ET reads until EAGAIN or FIN. A request followed by FIN used to return
    // 0 and the caller dropped the bytes already in the buffer. Return the
    // bytes from this call so they can be parsed; the next read reports EOF.
    if(total > 0) {
        return total;
    }
    return len;
}

ssize_t HttpConn::write(int* saveErrno) {
    ssize_t len = -1;
    do {
        len = writev(fd_, iov_, iovCnt_);
        if(len <= 0) {
            *saveErrno = errno;
            break;
        }
        if(iov_[0].iov_len + iov_[1].iov_len  == 0) { break; } /* 传输结束 */
        else if(static_cast<size_t>(len) > iov_[0].iov_len) {
            iov_[1].iov_base = (uint8_t*) iov_[1].iov_base + (len - iov_[0].iov_len);
            iov_[1].iov_len -= (len - iov_[0].iov_len);
            if(iov_[0].iov_len) {
                writeBuff_.retrieveAll();
                iov_[0].iov_len = 0;
            }
        }
        else {
            iov_[0].iov_base = (uint8_t*)iov_[0].iov_base + len; 
            iov_[0].iov_len -= len; 
            writeBuff_.retrieve(len);
        }
    } while(isET || ToWriteBytes() > 10240);
    return len;
}

bool HttpConn::process() {
    if(readBuff_.readableBytes() <= 0) {
        return false;
    }
    if(!HasCompleteHttpRequest(readBuff_)) {
        return false;
    }

    request_.Init();
    if(request_.parse(readBuff_)) {
        LOG_DEBUG("%s", request_.path().c_str());
        if(router_ && router_->Route(request_, writeBuff_, request_.IsKeepAlive())) {
            iov_[0].iov_base = const_cast<char*>(writeBuff_.peek());
            iov_[0].iov_len = writeBuff_.readableBytes();
            iovCnt_ = 1;
            return true;
        }
        response_.Init(srcDir, request_.path(), request_.IsKeepAlive(), 200);
    } else {
        response_.Init(srcDir, request_.path(), false, 400);
    }

    response_.MakeResponse(writeBuff_);
    /* 响应头 */
    iov_[0].iov_base = const_cast<char*>(writeBuff_.peek());
    iov_[0].iov_len = writeBuff_.readableBytes();
    iovCnt_ = 1;

    /* 文件 */
    if(response_.FileLen() > 0  && response_.File()) {
        iov_[1].iov_base = response_.File();
        iov_[1].iov_len = response_.FileLen();
        iovCnt_ = 2;
    }
    LOG_DEBUG("filesize:%zu, %d  to %zu", response_.FileLen(), iovCnt_, ToWriteBytes());
    return true;
}
