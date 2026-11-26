

#include "webserver.h"

#include <cstdlib>
#include <cstring>
#include <string>

using namespace std;

WebServer::WebServer(
            int port, int trigMode, int timeoutMS, bool OptLinger,
            int sqlPort, const char* sqlUser, const  char* sqlPwd,
            const char* dbName, int connPoolNum, int threadNum,
            bool openLog, int logLevel, int logQueSize):
            port_(port), openLinger_(OptLinger), timeoutMS_(timeoutMS), isClose_(false),
            eventLoop_(std::make_unique<EventLoop>()),
            threadpool_(std::make_unique<ThreadPool>(threadNum))
    {
    char* cwd = getcwd(nullptr, 0);
    assert(cwd);
    srcDir_ = cwd;
    free(cwd);
    srcDir_ += "/resources/";
    HttpConn::userCount = 0;
    HttpConn::srcDir = srcDir_.c_str();
    InitEventMode_(trigMode);
    if(openLog) {
        Log::Instance()->init(logLevel, "./log", ".log", logQueSize);
    }

    router_.RegisterDefaultRoutes();
    HttpConn::SetRouter(&router_);
    const char* envHost = getenv("DB_HOST");
    const char* sqlHost = envHost && envHost[0] ? envHost : "127.0.0.1";
    if(!SqlConnPool::Instance()->Init(sqlHost, sqlPort, sqlUser, sqlPwd, dbName, connPoolNum)) {
        isClose_ = true;
    }

    if(!isClose_ && !acceptor_.Open(port_, openLinger_)) { isClose_ = true; }
    if(!isClose_ && !eventLoop_->AddFd(acceptor_.Fd(), listenEvent_ | EPOLLIN)) { isClose_ = true; }

    if(openLog) {
        if(isClose_) { LOG_ERROR("========== Server init error!=========="); }
        else {
            LOG_INFO("========== Server init ==========");
            LOG_INFO("Port:%d, OpenLinger: %s", port_, OptLinger? "true":"false");
            LOG_INFO("Listen Mode: %s, OpenConn Mode: %s",
                            (listenEvent_ & EPOLLET ? "ET": "LT"),
                            (connEvent_ & EPOLLET ? "ET": "LT"));
            LOG_INFO("LogSys level: %d", logLevel);
            LOG_INFO("srcDir: %s", HttpConn::srcDir);
            LOG_INFO("DB Host: %s, User: %s", sqlHost, sqlUser ? sqlUser : "");
            LOG_INFO("SqlConnPool num: %d, ThreadPool num: %d", connPoolNum, threadNum);
        }
    }
}

WebServer::~WebServer() {
    isClose_ = true;
    SqlConnPool::Instance()->ClosePool();
}

void WebServer::InitEventMode_(int trigMode) {
    listenEvent_ = EPOLLRDHUP;
    connEvent_ = EPOLLONESHOT | EPOLLRDHUP;
    switch (trigMode)
    {
    case 0:
        break;
    case 1:
        connEvent_ |= EPOLLET;
        break;
    case 2:
        listenEvent_ |= EPOLLET;
        break;
    case 3:
        listenEvent_ |= EPOLLET;
        connEvent_ |= EPOLLET;
        break;
    default:
        listenEvent_ |= EPOLLET;
        connEvent_ |= EPOLLET;
        break;
    }
    HttpConn::isET = (connEvent_ & EPOLLET);
}

void WebServer::Start() {
    int timeMS = -1;  /* epoll wait timeout == -1 无事件将阻塞 */
    if(!isClose_) { LOG_INFO("========== Server start =========="); }
    while(!isClose_) {
        if(timeoutMS_ > 0) {
            timeMS = eventLoop_->GetNextTimeout();
        }
        int eventCnt = eventLoop_->Wait(timeMS);
        for(int i = 0; i < eventCnt; i++) {
            /* 处理事件 */
            int fd = eventLoop_->GetEventFd(i);
            uint32_t events = eventLoop_->GetEvents(i);
            if(fd == acceptor_.Fd()) {
                DealListen_();
            }
            else if(events & (EPOLLRDHUP | EPOLLHUP | EPOLLERR)) {
                assert(users_.count(fd) > 0);
                HttpConn* client = &users_[fd];
                if(client->InFlight() > 0) {
                    client->RequestClose();
                } else {
                    CloseConn_(client);
                }
            }
            else if(events & EPOLLIN) {
                assert(users_.count(fd) > 0);
                DealRead_(&users_[fd]);
            }
            else if(events & EPOLLOUT) {
                assert(users_.count(fd) > 0);
                DealWrite_(&users_[fd]);
            } else {
                LOG_ERROR("Unexpected event");
            }
        }
    }
}

void WebServer::SendError_(int fd, const char*info) {
    assert(fd > 0);
    int ret = send(fd, info, strlen(info), 0);
    if(ret < 0) {
        LOG_WARN("send error to client[%d] error!", fd);
    }
    close(fd);
}

void WebServer::CloseConn_(HttpConn* client) {
    assert(client);
    const int fd = client->GetFd();
    LOG_INFO("Client[%d] quit!", fd);
    // Drop the idle timer before close() so a reused fd cannot be closed
    // by this connection's callback. Close() itself is idempotent.
    eventLoop_->CancelTimer(fd);
    eventLoop_->DelFd(fd);
    client->Close();
}

void WebServer::ArmConnTimer_(HttpConn* client) {
    if(timeoutMS_ <= 0 || client == nullptr) {
        return;
    }
    const int fd = client->GetFd();
    const uint64_t gen = client->Generation();
    eventLoop_->AddTimer(fd, timeoutMS_, [this, client, gen] {
        if(client->Generation() != gen || client->IsClosed()) {
            return;
        }
        if(client->InFlight() > 0) {
            ArmConnTimer_(client);
            return;
        }
        CloseConn_(client);
    });
}

void WebServer::FinishFlight_(HttpConn* client, uint64_t generation) {
    const bool requested = client->CloseRequested();
    client->LeaveFlight();
    if(requested && client->Generation() == generation && !client->IsClosed()) {
        CloseConn_(client);
    }
}

void WebServer::AddClient_(int fd, sockaddr_in addr) {
    assert(fd > 0);
    users_[fd].init(fd, addr);
    ArmConnTimer_(&users_[fd]);
    eventLoop_->AddFd(fd, EPOLLIN | connEvent_);
    SetFdNonblock(fd);
    LOG_INFO("Client[%d] in!", users_[fd].GetFd());
}

void WebServer::DealListen_() {
    struct sockaddr_in addr;
    do {
        int fd = acceptor_.Accept(addr);
        if(fd < 0) {
            if(errno == EAGAIN || errno == EWOULDBLOCK) {
                return;
            }
            if(errno == EINTR || errno == ECONNABORTED) {
                continue;
            }
            // EMFILE/ENFILE still stop this round. Pausing the listen fd
            // until a connection closes needs a deferred re-arm; returning
            // avoids a level-triggered busy spin. ET callers already queued
            // stay pending until the next edge.
            LOG_ERROR("Accept error! errno=%d", errno);
            return;
        }
        if(fd == 0) {
            close(fd);
            continue;
        }
        if(HttpConn::userCount >= MAX_FD) {
            SendError_(fd, "Server busy!");
            LOG_WARN("Clients is full!");
            continue;
        }
        AddClient_(fd, addr);
    } while(listenEvent_ & EPOLLET);
}

void WebServer::DealRead_(HttpConn* client) {
    assert(client);
    client->EnterFlight();
    ExtendTime_(client);
    if(!threadpool_->Submit(std::bind(&WebServer::OnRead_, this, client))) {
        client->LeaveFlight();
        CloseConn_(client);
    }
}

void WebServer::DealWrite_(HttpConn* client) {
    assert(client);
    client->EnterFlight();
    ExtendTime_(client);
    if(!threadpool_->Submit(std::bind(&WebServer::OnWrite_, this, client))) {
        client->LeaveFlight();
        CloseConn_(client);
    }
}

void WebServer::ExtendTime_(HttpConn* client) {
    assert(client);
    if(timeoutMS_ > 0) { eventLoop_->AdjustTimer(client->GetFd(), timeoutMS_); }
}

void WebServer::OnRead_(HttpConn* client) {
    assert(client);
    const uint64_t generation = client->Generation();
    int readErrno = 0;
    const ssize_t ret = client->read(&readErrno);
    if(client->Generation() != generation || client->IsClosed()) {
        client->LeaveFlight();
        return;
    }
    if(ret <= 0 && readErrno != EAGAIN) {
        CloseConn_(client);
        FinishFlight_(client, generation);
        return;
    }
    OnProcess(client);
    FinishFlight_(client, generation);
}

void WebServer::OnProcess(HttpConn* client) {
    if(client->process()) {
        eventLoop_->ModFd(client->GetFd(), connEvent_ | EPOLLOUT);
    } else {
        eventLoop_->ModFd(client->GetFd(), connEvent_ | EPOLLIN);
    }
}

void WebServer::OnWrite_(HttpConn* client) {
    assert(client);
    const uint64_t generation = client->Generation();
    int writeErrno = 0;
    const ssize_t ret = client->write(&writeErrno);
    if(client->Generation() != generation || client->IsClosed()) {
        client->LeaveFlight();
        return;
    }
    if(client->ToWriteBytes() == 0) {
        /* 传输完成 */
        if(client->IsKeepAlive()) {
            OnProcess(client);
            FinishFlight_(client, generation);
            return;
        }
    }
    else if(ret < 0) {
        if(writeErrno == EAGAIN) {
            /* 继续传输 */
            eventLoop_->ModFd(client->GetFd(), connEvent_ | EPOLLOUT);
            FinishFlight_(client, generation);
            return;
        }
    }
    else if(ret > 0) {
        /* 非 ET 写了一部分，剩余字节还在。重新等待 EPOLLOUT。 */
        eventLoop_->ModFd(client->GetFd(), connEvent_ | EPOLLOUT);
        FinishFlight_(client, generation);
        return;
    }
    CloseConn_(client);
    FinishFlight_(client, generation);
}

int WebServer::SetFdNonblock(int fd) {
    assert(fd > 0);
    int flags = fcntl(fd, F_GETFL, 0);
    if(flags < 0) {
        return -1;
    }
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}
