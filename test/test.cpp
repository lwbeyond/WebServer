
#include "../code/pool/threadpool.h"
#include "../code/buffer/buffer.h"
#include "../code/http/httprequest.h"
#include "../code/http/httpresponse.h"
#include "../code/timer/heaptimer.h"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>
#include <unistd.h>

namespace {

void TestThreadPoolRunsTasks() {
    std::atomic<int> done{0};
    ThreadPool threadpool(6);
    for(int i = 0; i < 18; ++i) {
        assert(threadpool.Submit([&done] {
            done.fetch_add(1, std::memory_order_relaxed);
        }));
    }

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while(done.load(std::memory_order_relaxed) != 18 &&
          std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    assert(done.load(std::memory_order_relaxed) == 18);
}

void TestThreadPoolDestructorLetsQueuedTasksFinish() {
    std::atomic<int> done{0};
    {
        ThreadPool threadpool(2);
        for(int i = 0; i < 12; ++i) {
            assert(threadpool.Submit([&done] {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                done.fetch_add(1, std::memory_order_relaxed);
            }));
        }
    }

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while(done.load(std::memory_order_relaxed) != 12 &&
          std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    assert(done.load(std::memory_order_relaxed) == 12);
}

void TestBufferAppendRetrieveAndReuseSpace() {
    Buffer buff(8);
    buff.append("hello", 5);
    assert(buff.readableBytes() == 5);
    assert(std::string(buff.peek(), buff.readableBytes()) == "hello");

    buff.retrieve(2);
    assert(buff.readableBytes() == 3);
    buff.append("abcdef", 6);
    assert(buff.retrieveAllToStr() == "lloabcdef");

    buff.append(std::string("again"));
    assert(buff.retrieveAllToStr() == "again");
}

void TestBufferReadFdAndWriteFd() {
    int fds[2];
    assert(pipe(fds) == 0);

    const char input[] = "pipe-buffer";
    assert(write(fds[1], input, std::strlen(input)) == static_cast<ssize_t>(std::strlen(input)));

    int savedErrno = 0;
    Buffer inputBuff(4);
    assert(inputBuff.readFd(fds[0], &savedErrno) == static_cast<ssize_t>(std::strlen(input)));
    assert(savedErrno == 0);
    assert(inputBuff.retrieveAllToStr() == input);

    Buffer outputBuff;
    outputBuff.append("reply", 5);
    assert(outputBuff.writeFd(fds[1], &savedErrno) == 5);

    char output[16] = {0};
    assert(read(fds[0], output, sizeof(output)) == 5);
    assert(std::string(output) == "reply");

    close(fds[0]);
    close(fds[1]);
}

void TestHeapTimerFiresFirstNode() {
    bool fired = false;
    HeapTimer timer;
    timer.Add(1, MS(0), [&fired] {
        fired = true;
    });
    timer.NextTimeout();
    assert(fired);
}

void TestHeapTimerAdjustsExistingNode() {
    bool firstFired = false;
    bool secondFired = false;
    HeapTimer timer;
    timer.Add(1, MS(1000), [&firstFired] {
        firstFired = true;
    });
    timer.Add(2, MS(1000), [&secondFired] {
        secondFired = true;
    });

    timer.Adjust(1, MS(0));
    timer.NextTimeout();
    assert(firstFired);
    assert(!secondFired);
}

void TestHttpRequestParsesQueryAndDefaultHtml() {
    std::string request =
        "GET /oj?id=42 HTTP/1.1\r\n"
        "Host: 127.0.0.1\r\n"
        "Connection: close\r\n\r\n";

    Buffer buff;
    buff.append(request);
    HttpRequest req;
    assert(req.parse(buff));
    assert(req.path() == "/oj.html");
    assert(req.GetQuery("id") == "42");
}

void TestHttpPostBodyCanContainNewline() {
    const std::string body = "username=demo&problem_id=2&code=line1%0Aline2";
    std::string request =
        "POST /api/submit HTTP/1.1\r\n"
        "Host: 127.0.0.1\r\n"
        "content-type: application/x-www-form-urlencoded\r\n"
        "content-length: " + std::to_string(body.size()) + "\r\n"
        "connection: keep-alive\r\n\r\n" + body;

    Buffer buff;
    buff.append(request);
    HttpRequest req;
    assert(req.parse(buff));
    assert(req.IsKeepAlive());
    assert(req.GetPost("code") == "line1\nline2");
}

void TestHttpResponseBuildsStaticFileResponse() {
    char* cwd = getcwd(nullptr, 0);
    assert(cwd != nullptr);
    std::string srcDir = std::string(cwd) + "/resources";
    free(cwd);

    std::string path = "/index.html";
    Buffer buff;
    HttpResponse response;
    response.Init(srcDir, path, false, 200);
    response.MakeResponse(buff);

    std::string headers = buff.retrieveAllToStr();
    assert(headers.find("HTTP/1.1 200 OK\r\n") == 0);
    assert(headers.find("Content-Type: text/html\r\n") != std::string::npos);
    assert(response.File() != nullptr);
    assert(response.FileLen() > 0);
}

void TestHttpResponseRejectsParentTraversal() {
    char* cwd = getcwd(nullptr, 0);
    assert(cwd != nullptr);
    std::string srcDir = std::string(cwd) + "/resources";
    free(cwd);

    std::string path = "/../db/schema.sql";
    Buffer buff;
    HttpResponse response;
    response.Init(srcDir, path, false, 200);
    response.MakeResponse(buff);

    std::string headers = buff.retrieveAllToStr();
    assert(headers.find("HTTP/1.1 403 Forbidden\r\n") == 0);
}

} // namespace

int main() {
    TestThreadPoolRunsTasks();
    TestThreadPoolDestructorLetsQueuedTasksFinish();
    TestBufferAppendRetrieveAndReuseSpace();
    TestBufferReadFdAndWriteFd();
    TestHeapTimerFiresFirstNode();
    TestHeapTimerAdjustsExistingNode();
    TestHttpRequestParsesQueryAndDefaultHtml();
    TestHttpPostBodyCanContainNewline();
    TestHttpResponseBuildsStaticFileResponse();
    TestHttpResponseRejectsParentTraversal();
    std::cout << "test_runner: ok\n";
    return 0;
}
