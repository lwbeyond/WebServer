# WebServer + Mini OJ

基于 C++20 的轻量 WebServer 与 Mini OJ 示例项目，用于展示 Linux 网络编程、Reactor 模型、线程池、HTTP 解析、MySQL 连接池、Docker 隔离评测和异步日志的完整业务闭环。

## 要点

**基于 WebServer 的简易在线评测系统 | C++**

- 实现用户注册、登录、题目查看、代码提交功能，并返回 AC/WA/CE/TLE/RE 等评测结果。
- 通过 `/oj` 页面串起“注册/登录 -> 选择题目 -> 编写代码 -> 提交评测 -> 展示结果”的完整业务链路。
- **高并发处理**：采用非阻塞 socket、epoll I/O 复用和线程池，实现基于 Reactor 模式的并发请求处理架构。
- **HTTP 服务能力**：实现 HTTP 请求解析、静态资源响应、`/api/*` 路由分发和表单参数解析。
- **安全隔离评测**：使用 Docker worker 池执行用户代码，配置无网络、只读根文件系统、CPU/内存/pid 限制和 `no-new-privileges`。
- **数据库连接池**：使用 RAII 封装 MySQL 连接获取与归还，降低频繁创建和销毁数据库连接的开销。
- **异步日志系统**：采用单例模式与阻塞队列设计异步日志，支持多级别日志、后台写线程和按日期/行数滚动日志文件。
- **工程化启动**：提供 CMake 构建、Docker Compose MySQL、数据库初始化、清库脚本和端到端冒烟客户端。

## 快速启动

需要 Linux、CMake、MySQL client 开发库、Docker 和 Docker Compose。

```bash
./start.sh
```

脚本会启动 MySQL、预热两个 OJ worker 容器、构建项目、启动服务，并执行一次 `oj_client` 冒烟请求。服务启动后访问：

```text
http://localhost:1316/oj
```

默认演示账号：

```text
demo / demo
```

自定义数据库连接：

```bash
DB_HOST=127.0.0.1 DB_USER=webserver DB_PASS=webserver DB_NAME=webserver ./start.sh
```

清空并重建示例数据：

```bash
RESET_DB=1 ./start.sh
```

或单独执行：

```bash
./scripts/reset_db.sh
```

## 构建与自测

```bash
cmake -S . -B build-cmake
cmake --build build-cmake -j
./build-cmake/test_runner
```

`test_runner` 覆盖线程池、Buffer、定时器、HTTP 请求解析和静态响应。端到端 OJ 流程依赖 MySQL 与 Docker，建议通过 `./start.sh` 的冒烟客户端验证。

## 目录结构

```text
.
├── code
│   ├── net        EventLoop / Acceptor
│   ├── server     WebServer 编排
│   ├── http       HttpConn / HttpRequest / HttpResponse / Router
│   ├── oj         OjService / DockerPool
│   ├── pool       ThreadPool / SqlConnPool
│   ├── timer      HeapTimer
│   ├── log        Log / BlockDeque
│   └── main.cpp
├── resources      /oj 页面与静态资源
├── scripts        启动、清库脚本
├── tools          本地 OJ 冒烟客户端
├── db             schema 与 seed
├── test           轻量自测
├── CMakeLists.txt
└── architecture-guide.md
```

## 技术实现链路

### 1. 服务启动链路

1. `./start.sh` 启动 `docker-compose.yml` 中的 MySQL。
2. 脚本检查 `webserver` 数据库和 `problems` 表是否可查询。
3. 脚本清理当前项目目录下残留的旧 `build-cmake/server` 进程，避免端口 1316 被旧进程占用。
4. 脚本启动两个 Docker worker：`oj_worker_1`、`oj_worker_2`。
5. CMake 构建 `server`、`oj_client` 和 `test_runner`。
6. `server` 初始化日志、数据库连接池、DockerPool、Router、Acceptor 和 EventLoop。
7. `oj_client` 执行 `GET /api/problems`、`POST /api/login`、`POST /api/submit` 冒烟测试。

核心文件：

- [scripts/start_server.sh](scripts/start_server.sh)
- [code/main.cpp](code/main.cpp)
- [code/server/webserver.cpp](code/server/webserver.cpp)

### 2. Reactor 与 HTTP 请求链路

1. `Acceptor` 创建监听 socket，并设置非阻塞。
2. `EventLoop` 封装 `Epoller` 和 `HeapTimer`。
3. `WebServer::Start()` 阻塞在 `epoll_wait`。
4. 监听 fd 触发时，`DealListen_()` 接收连接并注册 `EPOLLIN | EPOLLONESHOT | EPOLLRDHUP`。
5. 客户端 fd 触发 `EPOLLIN` 后，读任务进入线程池。
6. `HttpConn::read()` 读取数据到 `readBuff_`。
7. `HttpConn` 确认完整 HTTP 请求已到齐，再交给 `HttpRequest::parse()`；`HttpRequest` 只做协议解析，不直接访问数据库。
8. `/api/*` 请求交给 `Router`；普通路径交给 `HttpResponse` 映射静态文件，映射生命周期由 RAII 对象管理。
9. 响应写入 `writeBuff_` 后，fd 切换为 `EPOLLOUT`。
10. `HttpConn::write()` 使用 `writev` 写回响应。

核心文件：

- [code/net/acceptor.cpp](code/net/acceptor.cpp)
- [code/net/event_loop.cpp](code/net/event_loop.cpp)
- [code/server/webserver.cpp](code/server/webserver.cpp)
- [code/http/httpconn.cpp](code/http/httpconn.cpp)
- [code/http/httprequest.cpp](code/http/httprequest.cpp)
- [code/http/httpresponse.cpp](code/http/httpresponse.cpp)

### 3. 注册与登录链路

1. 浏览器访问 `/oj`，加载 [resources/oj.html](resources/oj.html)、[resources/oj.css](resources/oj.css)、[resources/oj.js](resources/oj.js)。
2. 注册表单调用 `POST /api/register`，登录表单调用 `POST /api/login`。
3. `Router::RegisterDefaultRoutes()` 将 API 路由绑定到 `OjService`。
4. `OjService::RegisterUser()` 校验用户名和密码，查询用户是否已存在，写入 `users` 表。
5. `OjService::LoginUser()` 查询密码哈希并比对。
6. 前端将当前用户名保存到浏览器本地状态，用于后续提交。

当前登录态是 demo 级本地状态，不是生产级 session/token。真实系统应替换为 session、JWT 或服务端 token，并使用 bcrypt/argon2 替代教学级哈希。

核心文件：

- [code/http/router.cpp](code/http/router.cpp)
- [code/oj/ojservice.cpp](code/oj/ojservice.cpp)
- [db/schema.sql](db/schema.sql)

### 4. 题目展示与提交链路

1. 页面加载后调用 `GET /api/problems` 获取题目列表。
2. 选择题目后调用 `GET /api/problem?id=...` 获取题面、输入样例和输出样例。
3. 用户写入 C++ 代码并提交。
4. 前端调用 `POST /api/submit`，提交 `username`、`problem_id`、`code`。
5. `OjService::Evaluate()` 查询用户和题目，创建本次任务目录。
6. 服务写入 `main.cpp` 和 `input.txt`。
7. Docker worker 编译、运行用户代码。
8. 服务读取 `user_out.txt`，和 `output_example` 做右侧空白裁剪后的比较。
9. 结果写入 `submissions` 表并返回给页面。

核心文件：

- [resources/oj.js](resources/oj.js)
- [code/http/router.cpp](code/http/router.cpp)
- [code/oj/ojservice.cpp](code/oj/ojservice.cpp)
- [db/seed.sql](db/seed.sql)

### 5. Docker 隔离评测方案

Docker worker 不是每次提交动态创建，而是在启动脚本中提前创建两个长生命周期容器。评测时只从 `DockerPool` 取一个容器 ID，使用 `docker exec` 在该容器中编译和运行。

启动参数包括：

- `--network none`：容器内无网络。
- `--read-only`：根文件系统只读。
- `--pids-limit 128`：限制进程数量。
- `--cpus 1`、`--memory 512m`：限制 CPU 和内存。
- `--cap-drop ALL`：去掉 Linux capabilities。
- `--security-opt no-new-privileges`：禁止提权。
- `--user "$(id -u):$(id -g)"`：用宿主普通用户身份运行。
- `-v "$ROOT_DIR/oj_tasks:/oj/tasks"`：只挂载任务目录。

评测链路中使用 RAII 风格的 `ContainerLease`，确保异常返回时容器也会归还；`TaskDirGuard` 确保任务目录自动清理。

核心文件：

- [scripts/start_server.sh](scripts/start_server.sh)
- [code/oj/dockerpool.cpp](code/oj/dockerpool.cpp)
- [code/oj/ojservice.cpp](code/oj/ojservice.cpp)

### 6. MySQL 连接池与 RAII

1. `SqlConnPool::Init()` 启动时预创建固定数量的 MySQL TCP 连接。
2. 连接保存在队列中，信号量表示可用连接数量。
3. 业务代码通过 `SqlConnLease` 获取连接。
4. `SqlConnLease` 析构时自动归还连接，`MySqlResult` 析构时自动释放查询结果，避免早退路径忘记释放。
5. 连接池关闭是幂等的，初始化失败时 `WebServer` 不继续启动，避免出现空连接池服务仍对外响应的情况。

核心文件：

- [code/pool/sqlconnpool.cpp](code/pool/sqlconnpool.cpp)
- [code/pool/sqlconnRAII.h](code/pool/sqlconnRAII.h)

### 7. 异步日志系统

这部分已经实现，不是空描述。

实现结构：

1. `Log::Instance()` 使用函数内静态对象实现单例。
2. `Log::init()` 初始化日志级别、日志路径、文件名和异步队列。
3. 当 `maxQueueCapacity > 0` 时，日志进入异步模式：
   - 创建 `BlockDeque<std::string>` 阻塞队列。
   - 创建后台写线程 `FlushLogThread()`。
4. 业务线程调用 `LOG_INFO`、`LOG_WARN`、`LOG_ERROR` 等宏。
5. `Log::write()` 生成时间戳、日志级别和格式化正文。
6. 异步模式下，如果队列未满，日志字符串进入阻塞队列。
7. 后台线程在 `AsyncWrite_()` 中不断 `pop()` 日志并写入文件。
8. 队列满时退化为当前线程直接写文件，避免日志丢失。
9. 日志文件按日期和行数滚动。

需要注意：当前宏会在每条日志后调用 `flush()`，这是为了 demo 时更容易实时看到日志；如果追求更高吞吐，可以改成后台线程定时批量 flush。

核心文件：

- [code/log/log.h](code/log/log.h)
- [code/log/log.cpp](code/log/log.cpp)
- [code/log/blockqueue.h](code/log/blockqueue.h)

### 8. 定时器与连接回收

1. 新连接加入 `HeapTimer`。
2. 每次读写事件到达，`ExtendTime_()` 延长该连接过期时间。
3. `EventLoop::GetNextTimeout()` 返回下一次 epoll 等待超时时间。
4. 超时后触发回调关闭连接，减少空闲连接长期占用 fd。

`HeapTimer` 内部使用 `steady_clock` 和 `std::chrono::milliseconds` 表达超时，避免系统时间跳变影响连接回收。

核心文件：

- [code/timer/heaptimer.cpp](code/timer/heaptimer.cpp)
- [code/net/event_loop.cpp](code/net/event_loop.cpp)
- [code/server/webserver.cpp](code/server/webserver.cpp)

## 默认数据

首次启动会自动执行 [db/schema.sql](db/schema.sql) 和 [db/seed.sql](db/seed.sql)。

默认数据库用户：`webserver` / `webserver`。

默认题目：

- `1` Hello World
- `2` A + B

默认演示账号：

- `demo` / `demo`

## 已知边界与限制

- 这是学习/演示型项目，不是生产 OJ。
- OJ 评测仍同步占用 HTTP worker；更完整的方案是把评测拆到独立 judge 队列。
- HTTP parser 覆盖项目所需的常见请求，不支持完整 HTTP/1.1 语义、chunked body、multipart。
- 当前只使用示例输入输出，不是多测试点判题。
- 登录态保存在浏览器本地，密码哈希是教学级实现。
- Docker worker 做了基础隔离，但不能对抗完整恶意逃逸面。

更完整的架构说明见 [architecture-guide.md](architecture-guide.md)。
