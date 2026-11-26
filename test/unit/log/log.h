#ifndef WEBSERVER_TEST_LOG_STUB_H
#define WEBSERVER_TEST_LOG_STUB_H

// Test-only stand-in for code/log/log.h. The repo documents that logger but
// does not ship it. Logging stays off so pool tests do not touch the filesystem.

class Log {
public:
    static Log* Instance() {
        static Log inst;
        return &inst;
    }

    void init(int level, const char* path, const char* suffix, int maxQueueCapacity) {
        (void)level;
        (void)path;
        (void)suffix;
        (void)maxQueueCapacity;
        open_ = true;
    }

    bool IsOpen() const { return open_ && enabled_; }
    int GetLevel() const { return level_; }

    void write(int level, const char* format, ...) {
        (void)level;
        (void)format;
    }

    void flush() {}

private:
    bool open_ = false;
    bool enabled_ = false;
    int level_ = 0;
};

#define LOG_BASE(level, format, ...)                                  \
    do {                                                              \
        Log* log = Log::Instance();                                   \
        if(log->IsOpen() && log->GetLevel() <= (level)) {             \
            log->write((level), (format), ##__VA_ARGS__);             \
            log->flush();                                             \
        }                                                             \
    } while(0)

#define LOG_DEBUG(format, ...) LOG_BASE(0, format, ##__VA_ARGS__)
#define LOG_INFO(format, ...) LOG_BASE(1, format, ##__VA_ARGS__)
#define LOG_WARN(format, ...) LOG_BASE(2, format, ##__VA_ARGS__)
#define LOG_ERROR(format, ...) LOG_BASE(3, format, ##__VA_ARGS__)

#endif
