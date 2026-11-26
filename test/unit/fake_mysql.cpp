#include "fake_mysql.h"

#include <cstring>
#include <cstdlib>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

struct ResultStore {
    std::vector<std::vector<std::string>> rows;
    std::vector<std::vector<char*>> ptrs;
    size_t index = 0;
};

struct State {
    std::mutex mu;
    std::unordered_set<MYSQL*> live;
    std::unordered_map<MYSQL_RES*, ResultStore> results;
    int success_limit = -1;
    int connect_successes = 0;
    int init_failures_left = 0;
    int live_closed = 0;
    int double_closes = 0;
    int init_count = 0;
    int connect_attempts = 0;
    int free_results = 0;
    int double_free_results = 0;
};

State& MysqlState() {
    static State state;
    return state;
}

} // namespace

namespace fake_mysql {

void Reset() {
    State& state = MysqlState();
    std::lock_guard<std::mutex> lock(state.mu);
    for(MYSQL* handle : state.live) {
        std::free(handle);
    }
    state.live.clear();
    for(auto& item : state.results) {
        std::free(item.first);
    }
    state.results.clear();
    state.success_limit = -1;
    state.connect_successes = 0;
    state.init_failures_left = 0;
    state.live_closed = 0;
    state.double_closes = 0;
    state.init_count = 0;
    state.connect_attempts = 0;
    state.free_results = 0;
    state.double_free_results = 0;
}

void SetConnectSuccessLimit(int limit) {
    State& state = MysqlState();
    std::lock_guard<std::mutex> lock(state.mu);
    state.success_limit = limit;
    state.connect_successes = 0;
}

void SetInitFailureCount(int count) {
    State& state = MysqlState();
    std::lock_guard<std::mutex> lock(state.mu);
    state.init_failures_left = count;
}

int LiveCount() {
    State& state = MysqlState();
    std::lock_guard<std::mutex> lock(state.mu);
    return static_cast<int>(state.live.size());
}

int CloseCount() {
    State& state = MysqlState();
    std::lock_guard<std::mutex> lock(state.mu);
    return state.live_closed;
}

int DoubleCloseCount() {
    State& state = MysqlState();
    std::lock_guard<std::mutex> lock(state.mu);
    return state.double_closes;
}

int InitCount() {
    State& state = MysqlState();
    std::lock_guard<std::mutex> lock(state.mu);
    return state.init_count;
}

int ConnectAttemptCount() {
    State& state = MysqlState();
    std::lock_guard<std::mutex> lock(state.mu);
    return state.connect_attempts;
}

int ConnectSuccessCount() {
    State& state = MysqlState();
    std::lock_guard<std::mutex> lock(state.mu);
    return state.connect_successes;
}

bool IsLive(MYSQL* handle) {
    State& state = MysqlState();
    std::lock_guard<std::mutex> lock(state.mu);
    return state.live.count(handle) != 0;
}

int LiveResultCount() {
    State& state = MysqlState();
    std::lock_guard<std::mutex> lock(state.mu);
    return static_cast<int>(state.results.size());
}

int FreeResultCount() {
    State& state = MysqlState();
    std::lock_guard<std::mutex> lock(state.mu);
    return state.free_results;
}

int DoubleFreeResultCount() {
    State& state = MysqlState();
    std::lock_guard<std::mutex> lock(state.mu);
    return state.double_free_results;
}

MYSQL_RES* MakeResult(const std::vector<std::vector<const char*>>& rows) {
    auto* result = static_cast<MYSQL_RES*>(std::calloc(1, sizeof(MYSQL_RES)));
    State& state = MysqlState();
    std::lock_guard<std::mutex> lock(state.mu);
    ResultStore& store = state.results[result];
    store.rows.reserve(rows.size());
    for(const auto& row : rows) {
        std::vector<std::string> owned;
        owned.reserve(row.size());
        for(const char* cell : row) {
            owned.emplace_back(cell ? cell : "");
        }
        store.rows.push_back(std::move(owned));
    }
    store.ptrs.reserve(store.rows.size());
    for(auto& row : store.rows) {
        std::vector<char*> ptrs;
        ptrs.reserve(row.size());
        for(std::string& cell : row) {
            ptrs.push_back(cell.data());
        }
        store.ptrs.push_back(std::move(ptrs));
    }
    return result;
}

} // namespace fake_mysql

extern "C" {

MYSQL* STDCALL mysql_init(MYSQL* mysql) {
    State& state = MysqlState();
    std::lock_guard<std::mutex> lock(state.mu);
    state.init_count++;
    if(state.init_failures_left > 0) {
        state.init_failures_left--;
        return nullptr;
    }
    if(mysql == nullptr) {
        mysql = static_cast<MYSQL*>(std::calloc(1, sizeof(MYSQL)));
    }
    state.live.insert(mysql);
    return mysql;
}

int STDCALL mysql_options(MYSQL* mysql, enum mysql_option option, const void* arg) {
    (void)mysql;
    (void)option;
    (void)arg;
    return 0;
}

MYSQL* STDCALL mysql_real_connect(MYSQL* mysql, const char* host, const char* user,
                                  const char* passwd, const char* db, unsigned int port,
                                  const char* unix_socket, unsigned long clientflag) {
    (void)host;
    (void)user;
    (void)passwd;
    (void)db;
    (void)port;
    (void)unix_socket;
    (void)clientflag;
    State& state = MysqlState();
    std::lock_guard<std::mutex> lock(state.mu);
    state.connect_attempts++;
    if(mysql == nullptr || state.live.count(mysql) == 0) {
        return nullptr;
    }
    if(state.success_limit >= 0 && state.connect_successes >= state.success_limit) {
        return nullptr;
    }
    state.connect_successes++;
    return mysql;
}

const char* STDCALL mysql_error(MYSQL* mysql) {
    (void)mysql;
    return "fake mysql error";
}

void STDCALL mysql_close(MYSQL* sock) {
    State& state = MysqlState();
    std::lock_guard<std::mutex> lock(state.mu);
    if(sock == nullptr || state.live.erase(sock) == 0) {
        state.double_closes++;
        return;
    }
    state.live_closed++;
    std::free(sock);
}

void STDCALL mysql_server_end(void) {}

void STDCALL mysql_free_result(MYSQL_RES* result) {
    if(result == nullptr) {
        return;
    }
    State& state = MysqlState();
    std::lock_guard<std::mutex> lock(state.mu);
    auto it = state.results.find(result);
    if(it == state.results.end()) {
        state.double_free_results++;
        return;
    }
    state.results.erase(it);
    state.free_results++;
    std::free(result);
}

unsigned long STDCALL mysql_real_escape_string(MYSQL* mysql, char* to, const char* from, unsigned long length) {
    (void)mysql;
    if(to == nullptr || from == nullptr) {
        return 0;
    }
    std::memcpy(to, from, length);
    to[length] = '\0';
    return length;
}

int STDCALL mysql_query(MYSQL* mysql, const char* query) {
    (void)mysql;
    (void)query;
    return 1;
}

MYSQL_RES* STDCALL mysql_store_result(MYSQL* mysql) {
    (void)mysql;
    return nullptr;
}

MYSQL_ROW STDCALL mysql_fetch_row(MYSQL_RES* result) {
    if(result == nullptr) {
        return nullptr;
    }
    State& state = MysqlState();
    std::lock_guard<std::mutex> lock(state.mu);
    auto it = state.results.find(result);
    if(it == state.results.end()) {
        return nullptr;
    }
    ResultStore& store = it->second;
    if(store.index >= store.ptrs.size()) {
        return nullptr;
    }
    return store.ptrs[store.index++].data();
}

} // extern "C"
