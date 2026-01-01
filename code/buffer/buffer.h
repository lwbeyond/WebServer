
#ifndef BUFFER_H
#define BUFFER_H

#include <cstddef>
#include <string>
#include <string_view>
#include <sys/types.h>
#include <vector>

class Buffer {
public:
    explicit Buffer(size_t initBuffSize = 1024);
    ~Buffer() = default;

    size_t writableBytes() const;
    size_t readableBytes() const;
    size_t prependableBytes() const;

    const char* peek() const;
    void ensureWritable(size_t len);
    void hasWritten(size_t len);

    void retrieve(size_t len);
    void retrieveUntil(const char* end);

    void retrieveAll();
    std::string retrieveAllToStr();

    const char* beginWriteConst() const;
    char* beginWrite();

    void append(std::string_view str);
    void append(const char* str, size_t len);
    void append(const void* data, size_t len);
    void append(const Buffer& buff);

    ssize_t readFd(int fd, int* saveErrno);
    ssize_t writeFd(int fd, int* saveErrno);

    size_t WritableBytes() const { return writableBytes(); }
    size_t ReadableBytes() const { return readableBytes(); }
    size_t PrependableBytes() const { return prependableBytes(); }
    const char* Peek() const { return peek(); }
    void EnsureWriteable(size_t len) { ensureWritable(len); }
    void HasWritten(size_t len) { hasWritten(len); }
    void Retrieve(size_t len) { retrieve(len); }
    void RetrieveUntil(const char* end) { retrieveUntil(end); }
    void RetrieveAll() { retrieveAll(); }
    std::string RetrieveAllToStr() { return retrieveAllToStr(); }
    const char* BeginWriteConst() const { return beginWriteConst(); }
    char* BeginWrite() { return beginWrite(); }
    void Append(const std::string& str) { append(str); }
    void Append(const char* str, size_t len) { append(str, len); }
    void Append(const void* data, size_t len) { append(data, len); }
    void Append(const Buffer& buff) { append(buff); }
    ssize_t ReadFd(int fd, int* saveErrno) { return readFd(fd, saveErrno); }
    ssize_t WriteFd(int fd, int* saveErrno) { return writeFd(fd, saveErrno); }

private:
    char* BeginPtr_();
    const char* BeginPtr_() const;
    void MakeSpace_(size_t len);

    std::vector<char> buffer_;
    size_t readPos_;
    size_t writePos_;
};

#endif //BUFFER_H
