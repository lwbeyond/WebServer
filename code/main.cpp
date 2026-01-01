
#include <unistd.h>
#include <cstdlib>

#include <sstream>
#include <vector>

#include "oj/dockerpool.h"
#include "server/webserver.h"

namespace {

std::vector<std::string> SplitCsv(const std::string& input) {
    std::vector<std::string> out;
    std::stringstream ss(input);
    std::string item;
    while(std::getline(ss, item, ',')) {
        if(!item.empty()) {
            out.push_back(item);
        }
    }
    return out;
}

} // namespace

int main() {
    /* 守护进程 后台运行 */
    //daemon(1, 0); 

    const char* envContainers = getenv("OJ_DOCKER_CONTAINERS");
    if(envContainers && envContainers[0] != '\0') {
        DockerPool::Instance().Init(SplitCsv(envContainers));
    } else {
        DockerPool::Instance().Init({"oj_worker_1", "oj_worker_2"});
    }

    const char* dbHost = getenv("DB_HOST");
    const char* dbUser = getenv("DB_USER");
    const char* dbPass = getenv("DB_PASS");
    const char* dbName = getenv("DB_NAME");
    int dbPort = 3306;
    if(const char* dbPortEnv = getenv("DB_PORT")) {
        dbPort = atoi(dbPortEnv);
    }

    WebServer server(
        1316, 3, 60000, false,                         /* 端口 ET模式 timeoutMs 优雅退出  */
        dbPort, dbUser ? dbUser : "webserver", dbPass ? dbPass : "webserver",
        dbName ? dbName : "webserver",               /* Mysql配置 */
        12, 6, true, 1, 1024);                         /* 连接池数量 线程池数量 日志开关 日志等级 日志异步队列容量 */
    server.Start();
} 
  
