/*
 * Acceptor wrapper for listen socket.
 */
#ifndef NET_ACCEPTOR_H
#define NET_ACCEPTOR_H

#include <netinet/in.h>

class Acceptor {
public:
    Acceptor();
    ~Acceptor();

    bool Open(int port, bool openLinger);
    int Fd() const;
    int Accept(sockaddr_in& addr);

private:
    int listenFd_;
    static int SetFdNonblock_(int fd);
};

#endif
