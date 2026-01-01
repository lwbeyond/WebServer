# 架构说明

本文档描述当前真实实现、边界和后续演进方向。它以代码为准，不把 demo 能力包装成生产级能力。

## 总览

项目由一个 C++20 WebServer 和一个 Mini OJ 业务模块组成：

```text
Client
  |
  v
Acceptor / EventLoop / Epoller / HeapTimer
  |
  v
HttpConn + ThreadPool
  |
  +--> HttpRequest / HttpResponse
  |
  +--> Router (/api/*)
          |
          v
        OjService
          |
          +--> SqlConnPool / MySQL
          |
          +--> DockerPool / docker exec / oj_tasks
```

## 分层职责

- Net：[EventLoop](code/net/event_loop.cpp)、[Acceptor](code/net/acceptor.cpp)、[Epoller](code/server/epoller.cpp)、[HeapTimer](code/timer/heaptimer.cpp)，负责 fd 事件、监听 socket 和连接超时。
- Server：[WebServer](code/server/webserver.cpp)，负责启动、连接表、事件分发和线程池任务投递。
- HTTP：[HttpConn](code/http/httpconn.cpp)、[HttpRequest](code/http/httprequest.cpp)、[HttpResponse](code/http/httpresponse.cpp)、[Router](code/http/router.cpp)，负责协议解析、路由分发与响应生成。`HttpRequest` 不直接访问数据库，业务行为收敛在 `Router` / `OjService`。
- App：[OjService](code/oj/ojservice.cpp)，负责注册登录、题目查询、提交校验、任务目录、评测结果和提交入库。
- Infra：[ThreadPool](code/pool/threadpool.h)、[SqlConnPool](code/pool/sqlconnpool.cpp)、[DockerPool](code/oj/dockerpool.cpp)、日志与脚本。

## HTTP 请求生命周期

1. `Acceptor` 接收连接，`WebServer` 注册 fd 到 epoll。
2. `EPOLLIN` 到达后，连接读任务进入线程池。
3. `HttpConn` 先确认完整 HTTP 请求已到齐，再交给 `HttpRequest` 解析。
4. `/api/*` 走 `Router`，静态资源走 `HttpResponse`。
5. 响应写入 `writeBuff_`，fd 改为 `EPOLLOUT`，写任务继续由线程池执行。
6. keep-alive 请求复用连接；非 keep-alive 或写完后关闭连接。

当前模型是 single-reactor + worker thread 处理 I/O 和业务。`epoll_ctl` 可跨线程调用，但连接对象生命周期仍要保持谨慎：后续如果继续演进，推荐把 fd 状态变更收敛回 EventLoop 任务队列，减少 worker 直接操作连接对象。

## 业务链路

1. 浏览器访问 `/oj`，加载账号面板、题目列表和提交面板。
2. 用户通过 `POST /api/register` 创建账号，或通过 `POST /api/login` 校验账号密码。
3. 前端把当前用户名保存在浏览器本地状态，用于后续提交。
4. 页面调用 `GET /api/problems` 与 `GET /api/problem?id=...` 展示题目。
5. 用户提交代码后，页面调用 `POST /api/submit` 并展示 AC/WA/CE/TLE/RE。

当前登录态是 demo 级本地状态，不是生产 session/token。

## Mini OJ 评测流程

1. 客户端提交 `POST /api/submit`，参数包含 `username`、`problem_id`、`code`。
2. `OjService` 查询用户和题目，创建唯一任务目录。
3. 源码和输入写入 `oj_tasks/task_*`。
4. `DockerPool` 分配预热容器。
5. 服务端通过 `docker exec` 在容器内编译并执行。
6. 读取输出，与题目期望输出做右侧空白裁剪后的对比。
7. 写入 `submissions`，自动清理任务目录，归还容器。

Docker worker 由 [scripts/start_server.sh](scripts/start_server.sh) 创建，限制包括无网络、只读根、CPU/内存/pid 限制、cap drop、`no-new-privileges`、宿主 UID/GID 运行。它能降低 demo 风险，但不是完整安全沙箱。

## 数据模型

- `users(id, username, password_hash, created_at)`
- `problems(id, title, description, input_example, output_example)`
- `submissions(id, user_id, problem_id, code, status, runtime_ms, created_at)`

Schema 见 [db/schema.sql](db/schema.sql)，示例数据见 [db/seed.sql](db/seed.sql)。

## 已修正的关键问题

- 线程池 `isClosed` 初始化，避免 worker 随机退出。
- 线程池不再 detach worker，析构时停止接收任务并 join。
- fd 非阻塞设置使用 `F_GETFL`，避免误用 descriptor flags。
- `HeapTimer::siftup_` 修复 size_t 下溢，并改用 `steady_clock` / `std::chrono::milliseconds` 表达超时。
- 静态响应修复 `mmap` 错误判断，并拒绝 `..` 路径；映射文件和 MySQL 查询结果已由 RAII 对象兜底释放。
- HTTP 连接层先等待完整请求，POST body 按 `Content-Length` 消费。
- HTTP header key 按大小写不敏感处理，静态响应 header 统一为标准 `Content-Type` / `Content-Length`。
- 新增 `/api/register`、`/api/login`，`/oj` 页面串起注册、登录、选题、提交和结果展示。
- OJ 任务目录使用唯一 ID、自动清理；Docker 容器租约析构兜底归还。
- 注册/登录 SQL 使用 `mysql_real_escape_string`，不再直接拼接用户名。
- `test_runner` 改成非交互轻量自测。
- 启动脚本会停止当前项目目录下残留的旧 server，并在新 server 启动失败时直接退出。

## 当前限制

- OJ 评测仍同步运行在 HTTP worker 中，提交量上来会占满 Web 线程池。
- HTTP parser 只覆盖项目需要的常见请求，不支持完整 HTTP/1.1 语义、chunked body、multipart。
- 评测只使用示例输入输出，不是多测试点判题。
- 密码哈希为教学级 FNV，不适合真实账号系统。
- Docker 隔离是 demo 级，不能对抗恶意代码的完整逃逸面。

## 后续演进优先级

1. 将 OJ 评测从 HTTP worker 拆到独立 judge 队列，HTTP 只提交任务和查询结果。
2. 给 EventLoop 增加跨线程任务队列，让 fd 状态变更回到 loop 线程。
3. 引入更完整的 HTTP parser 或补齐 chunked、header/body 限制和错误码。
4. 评测模型升级为多测试点、时间/内存统计、编译错误输出截断。
5. 密码哈希替换为 bcrypt/argon2，登录态改为 token/session。
