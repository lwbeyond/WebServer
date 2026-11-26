
#ifndef WEBSERVER_H
#define WEBSERVER_H

#include <memory>
#include <string>
#include <unordered_map>
#include <fcntl.h>       // fcntl()
#include <unistd.h>      // close()
#include <assert.h>
#include <errno.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#include "../log/log.h"
#include "../net/acceptor.h"
#include "../net/event_loop.h"
#include "../pool/sqlconnpool.h"
#include "../pool/threadpool.h"
#include "../pool/sqlconnRAII.h"
#include "../http/httpconn.h"
#include "../http/router.h"

class WebServer {
public:
    WebServer(
        int port, int trigMode, int timeoutMS, bool OptLinger, 
        int sqlPort, const char* sqlUser, const  char* sqlPwd, 
        const char* dbName, int connPoolNum, int threadNum,
        bool openLog, int logLevel, int logQueSize);

    ~WebServer();
    void Start();

private:
    void InitEventMode_(int trigMode);
    void AddClient_(int fd, sockaddr_in addr);
  
    void DealListen_();
    void DealWrite_(HttpConn* client);
    void DealRead_(HttpConn* client);

    void SendError_(int fd, const char*info);
    void ExtendTime_(HttpConn* client);
    void ArmConnTimer_(HttpConn* client);
    void CloseConn_(HttpConn* client);
    void FinishFlight_(HttpConn* client, uint64_t generation);

    void OnRead_(HttpConn* client);
    void OnWrite_(HttpConn* client);
    void OnProcess(HttpConn* client);

    static const int MAX_FD = 65536;

    static int SetFdNonblock(int fd);

    int port_;
    bool openLinger_;
    int timeoutMS_;  /* 毫秒MS */
    bool isClose_;
    std::string srcDir_;
    
    uint32_t listenEvent_;
    uint32_t connEvent_;
   
    // Declared before the pool so ~ThreadPool joins workers while the
    // connections and the event loop are still alive.
    std::unique_ptr<EventLoop> eventLoop_;
    std::unordered_map<int, HttpConn> users_;
    std::unique_ptr<ThreadPool> threadpool_;
    Router router_;
    Acceptor acceptor_;
};


#endif //WEBSERVER_H
