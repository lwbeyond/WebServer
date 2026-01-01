/*
 * Mini OJ service helpers.
 */
#include "ojservice.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <fstream>
#include <sstream>
#include <system_error>
#include <thread>
#include <utility>
#include <sys/wait.h>
#include <unistd.h>

#include "../log/log.h"
#include "../pool/sqlconnRAII.h"
#include "dockerpool.h"

namespace {

std::string TrimRight(const std::string& input) {
    size_t end = input.find_last_not_of(" \t\r\n");
    if(end == std::string::npos) {
        return "";
    }
    return input.substr(0, end + 1);
}

std::string HashPassword(const std::string& pwd) {
    const uint64_t fnvOffset = 1469598103934665603ULL;
    const uint64_t fnvPrime = 1099511628211ULL;
    uint64_t hash = fnvOffset;
    for(unsigned char c : pwd) {
        hash ^= static_cast<uint64_t>(c);
        hash *= fnvPrime;
    }
    return std::to_string(hash);
}

bool IsValidCredential(const std::string& username, const std::string& password) {
    if(username.empty() || password.empty()) {
        return false;
    }
    if(username.size() > 64 || password.size() > 128) {
        return false;
    }
    return std::all_of(username.begin(), username.end(), [](unsigned char ch) {
        return std::isalnum(ch) || ch == '_' || ch == '-';
    });
}

bool EnsureDir(const std::string& path) {
    std::error_code ec;
    if(std::filesystem::exists(path, ec)) {
        return std::filesystem::is_directory(path, ec);
    }
    return std::filesystem::create_directories(path, ec);
}

bool WriteFile(const std::string& path, const std::string& content) {
    std::ofstream out(path.c_str(), std::ios::out | std::ios::trunc);
    if(!out.is_open()) {
        return false;
    }
    out << content;
    return true;
}

std::string ReadFile(const std::string& path) {
    std::ifstream in(path.c_str(), std::ios::in);
    if(!in.is_open()) {
        return "";
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

int RunCommand(const std::string& cmd) {
    int ret = system(cmd.c_str());
    if(ret == -1) {
        return -1;
    }
    if(WIFEXITED(ret)) {
        return WEXITSTATUS(ret);
    }
    return -1;
}

std::string EscapeSql(MYSQL* sql, const std::string& input) {
    std::string escaped;
    escaped.resize(input.size() * 2 + 1);
    unsigned long len = mysql_real_escape_string(sql, &escaped[0], input.c_str(), input.size());
    escaped.resize(len);
    return escaped;
}

bool FetchProblem(int id, ProblemDetail& out) {
    SqlConnLease conn;
    if(!conn) {
        return false;
    }
    char query[256] = {0};
    snprintf(query, sizeof(query),
             "SELECT id, title, description, input_example, output_example FROM problems WHERE id=%d LIMIT 1", id);
    if(mysql_query(conn.Get(), query)) {
        return false;
    }
    MySqlResult res(mysql_store_result(conn.Get()));
    if(!res) {
        return false;
    }
    MYSQL_ROW row = res.FetchRow();
    if(!row) {
        return false;
    }
    out.id = atoi(row[0]);
    out.title = row[1] ? row[1] : "";
    out.description = row[2] ? row[2] : "";
    out.inputExample = row[3] ? row[3] : "";
    out.outputExample = row[4] ? row[4] : "";
    return true;
}

bool GetUserIdByName(const std::string& username, int& userId) {
    SqlConnLease conn;
    if(!conn) {
        LOG_ERROR("GetUserIdByName failed: no MySQL connection");
        return false;
    }
    std::string esc = EscapeSql(conn.Get(), username);
    std::string query = "SELECT id FROM users WHERE username='" + esc + "' LIMIT 1";
    if(mysql_query(conn.Get(), query.c_str())) {
        LOG_ERROR("GetUserIdByName query error: %s", mysql_error(conn.Get()));
        return false;
    }
    MySqlResult res(mysql_store_result(conn.Get()));
    if(!res) {
        LOG_ERROR("GetUserIdByName store result error: %s", mysql_error(conn.Get()));
        return false;
    }
    MYSQL_ROW row = res.FetchRow();
    if(!row) {
        userId = -1;
        return true;
    }
    userId = atoi(row[0]);
    return true;
}

bool FetchPasswordHash(const std::string& username, std::string& passwordHash) {
    SqlConnLease conn;
    if(!conn) {
        LOG_ERROR("FetchPasswordHash failed: no MySQL connection");
        return false;
    }
    std::string esc = EscapeSql(conn.Get(), username);
    std::string query = "SELECT password_hash FROM users WHERE username='" + esc + "' LIMIT 1";
    if(mysql_query(conn.Get(), query.c_str())) {
        LOG_ERROR("FetchPasswordHash query error: %s", mysql_error(conn.Get()));
        return false;
    }
    MySqlResult res(mysql_store_result(conn.Get()));
    if(!res) {
        LOG_ERROR("FetchPasswordHash store result error: %s", mysql_error(conn.Get()));
        return false;
    }
    MYSQL_ROW row = res.FetchRow();
    if(!row) {
        passwordHash.clear();
        return true;
    }
    passwordHash = row[0] ? row[0] : "";
    return true;
}

bool InsertUser(const std::string& username, const std::string& passwordHash) {
    SqlConnLease conn;
    if(!conn) {
        LOG_ERROR("InsertUser failed: no MySQL connection");
        return false;
    }
    std::string usernameEsc = EscapeSql(conn.Get(), username);
    std::string passwordEsc = EscapeSql(conn.Get(), passwordHash);
    std::string query = "INSERT INTO users(username, password_hash) VALUES('" +
        usernameEsc + "','" + passwordEsc + "')";
    if(mysql_query(conn.Get(), query.c_str())) {
        LOG_ERROR("InsertUser query error: %s", mysql_error(conn.Get()));
        return false;
    }
    return true;
}

std::string NewTaskId() {
    static std::atomic<uint64_t> seq{0};
    auto now = std::chrono::high_resolution_clock::now().time_since_epoch();
    auto nanos = std::chrono::duration_cast<std::chrono::nanoseconds>(now).count();
    std::ostringstream ss;
    ss << "task_" << nanos << "_" << getpid() << "_"
       << std::hash<std::thread::id>{}(std::this_thread::get_id()) << "_"
       << seq.fetch_add(1, std::memory_order_relaxed);
    return ss.str();
}

class TaskDirGuard {
public:
    explicit TaskDirGuard(std::string path) : path_(std::move(path)) {}
    ~TaskDirGuard() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
        if(ec) {
            LOG_WARN("failed to cleanup task dir %s: %s", path_.c_str(), ec.message().c_str());
        }
    }

private:
    std::string path_;
};

class ContainerLease {
public:
    ContainerLease(DockerPool& pool, std::string id)
        : pool_(&pool), id_(std::move(id)) {}

    ~ContainerLease() {
        Release();
    }

    const std::string& Id() const {
        return id_;
    }

    void Release() {
        if(pool_ && !id_.empty()) {
            pool_->Release(id_);
            id_.clear();
        }
    }

private:
    DockerPool* pool_;
    std::string id_;
};

bool InsertSubmission(int userId, int problemId, const std::string& code,
                      const std::string& status, int runtimeMs) {
    SqlConnLease conn;
    if(!conn) {
        return false;
    }
    std::string codeEsc = EscapeSql(conn.Get(), code);
    std::string statusEsc = EscapeSql(conn.Get(), status);
    std::ostringstream ss;
    ss << "INSERT INTO submissions(user_id, problem_id, code, status, runtime_ms) VALUES(";
    ss << userId << "," << problemId << ",'" << codeEsc << "','" << statusEsc << "'," << runtimeMs << ")";
    if(mysql_query(conn.Get(), ss.str().c_str())) {
        return false;
    }
    return true;
}

} // namespace

UserAuthResult OjService::RegisterUser(const std::string& username, const std::string& password) {
    UserAuthResult result{false, "ERROR", "", ""};
    if(!IsValidCredential(username, password)) {
        result.status = "INVALID";
        result.detail = "invalid username or password";
        return result;
    }

    int userId = -1;
    if(!GetUserIdByName(username, userId)) {
        result.status = "DB_ERROR";
        result.detail = "db error";
        return result;
    }
    if(userId > 0) {
        result.status = "USER_EXISTS";
        result.detail = "user already exists";
        return result;
    }

    if(!InsertUser(username, HashPassword(password))) {
        result.status = "DB_ERROR";
        result.detail = "db error";
        return result;
    }

    result.ok = true;
    result.status = "OK";
    result.detail = "registered";
    result.username = username;
    return result;
}

UserAuthResult OjService::LoginUser(const std::string& username, const std::string& password) {
    UserAuthResult result{false, "ERROR", "", ""};
    if(!IsValidCredential(username, password)) {
        result.status = "INVALID";
        result.detail = "invalid username or password";
        return result;
    }

    std::string passwordHash;
    if(!FetchPasswordHash(username, passwordHash)) {
        result.status = "DB_ERROR";
        result.detail = "db error";
        return result;
    }
    if(passwordHash.empty()) {
        result.status = "NO_USER";
        result.detail = "user not found";
        return result;
    }
    if(passwordHash != HashPassword(password)) {
        result.status = "BAD_PASSWORD";
        result.detail = "bad password";
        return result;
    }

    result.ok = true;
    result.status = "OK";
    result.detail = "logged in";
    result.username = username;
    return result;
}

bool OjService::ListProblems(std::vector<ProblemSummary>& out) {
    SqlConnLease conn;
    if(!conn) {
        LOG_ERROR("ListProblems failed: no MySQL connection");
        return false;
    }
    if(mysql_query(conn.Get(), "SELECT id, title FROM problems ORDER BY id ASC")) {
        LOG_ERROR("ListProblems query error: %s", mysql_error(conn.Get()));
        return false;
    }
    MySqlResult res(mysql_store_result(conn.Get()));
    if(!res) {
        LOG_ERROR("ListProblems store result error: %s", mysql_error(conn.Get()));
        return false;
    }
    MYSQL_ROW row;
    while((row = res.FetchRow()) != nullptr) {
        ProblemSummary item;
        item.id = atoi(row[0]);
        item.title = row[1] ? row[1] : "";
        out.push_back(item);
    }
    return true;
}

bool OjService::GetProblem(int id, ProblemDetail& out) {
    return FetchProblem(id, out);
}

OjResult OjService::Evaluate(const std::string& username, int problemId, const std::string& code) {
    OjResult result;
    result.status = "ERROR";
    result.detail = "";
    result.runtimeMs = 0;

    if(username.empty() || code.empty() || problemId <= 0) {
        result.detail = "missing fields";
        return result;
    }

    if(code.size() > 64 * 1024) {
        result.status = "CODE_TOO_LARGE";
        result.detail = "code exceeds 64KB";
        return result;
    }

    int userId = 0;
    if(!GetUserIdByName(username, userId)) {
        result.status = "DB_ERROR";
        result.detail = "db error";
        return result;
    }
    if(userId <= 0) {
        result.status = "NO_USER";
        result.detail = "user not found";
        return result;
    }

    ProblemDetail problem;
    if(!FetchProblem(problemId, problem)) {
        result.status = "NO_PROBLEM";
        result.detail = "problem not found";
        return result;
    }

    std::string taskRoot = "./oj_tasks";
    std::string taskId = NewTaskId();
    std::string taskDir = taskRoot + "/" + taskId;

    if(!EnsureDir(taskRoot) || !EnsureDir(taskDir)) {
        result.status = "SERVER_ERROR";
        result.detail = "failed to create task dir";
        return result;
    }
    TaskDirGuard taskGuard(taskDir);

    if(!WriteFile(taskDir + "/main.cpp", code) ||
       !WriteFile(taskDir + "/input.txt", problem.inputExample)) {
        result.status = "SERVER_ERROR";
        result.detail = "failed to write task files";
        return result;
    }

    DockerPool& pool = DockerPool::Instance();
    ContainerLease lease(pool, pool.Acquire());
    if(lease.Id().empty()) {
        result.status = "NO_WORKER";
        result.detail = "docker pool not ready";
        return result;
    }

    std::string containerDir = "/oj/tasks/" + taskId;
    std::string compileCmd = "docker exec " + lease.Id() +
                             " /bin/sh -c \"timeout 3s g++ -O2 -std=c++20 " +
                             containerDir + "/main.cpp -o " +
                             containerDir + "/a.out\"";

    int compileExit = RunCommand(compileCmd);
    if(compileExit != 0) {
        result.status = "CE";
        result.detail = "compile error";
        lease.Release();
        InsertSubmission(userId, problemId, code, result.status, result.runtimeMs);
        return result;
    }

    std::string runCmd = "docker exec " + lease.Id() +
                         " /bin/sh -c \"ulimit -f 1024; timeout 2s " +
                         containerDir + "/a.out < " + containerDir +
                         "/input.txt > " + containerDir +
                         "/user_out.txt\"";
    auto runStart = std::chrono::steady_clock::now();
    int runExit = RunCommand(runCmd);
    result.runtimeMs = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - runStart).count());
    lease.Release();

    if(runExit == 124) {
        result.status = "TLE";
        result.detail = "time limit exceeded";
        InsertSubmission(userId, problemId, code, result.status, result.runtimeMs);
        return result;
    }
    if(runExit != 0) {
        result.status = "RE";
        result.detail = "runtime error";
        InsertSubmission(userId, problemId, code, result.status, result.runtimeMs);
        return result;
    }

    std::string userOut = ReadFile(taskDir + "/user_out.txt");
    std::string expectOut = problem.outputExample;

    if(TrimRight(userOut) == TrimRight(expectOut)) {
        result.status = "AC";
        result.detail = "accepted";
    } else {
        result.status = "WA";
        result.detail = "wrong answer";
    }

    InsertSubmission(userId, problemId, code, result.status, result.runtimeMs);
    return result;
}
