# Core Modernization Notes

这份文档记录 `refactor-core-modernization` 分支已经完成的核心现代化工作。它不是项目总览；项目使用方式见 [readme.md](readme.md)，真实架构边界见 [architecture-guide.md](architecture-guide.md)。

## 目标

- 保留非阻塞 socket、epoll、Reactor、线程池、Buffer、HeapTimer、MySQL 连接池、静态文件 mmap 响应等原有技术点。
- 将老旧 C++14 风格代码升级为更清晰的 C++20 表达。
- 用 RAII 收敛资源生命周期，减少裸 `close`、`free`、`munmap`、`mysql_free_result`。
- 让 HTTP 协议解析和 OJ 业务逻辑解耦。
- 通过测试和端到端冒烟确认行为没有偏离。

## 已完成

- 增加核心护栏测试，覆盖 `ThreadPool`、`Buffer`、`HeapTimer`、`HttpRequest`、`HttpResponse`。
- `Buffer` 去掉伪线程安全的 atomic 下标，新增小写现代接口；旧大写接口作为兼容包装保留。
- `ThreadPool` 不再 detach worker，析构时停止接收任务并 join；新增 `Submit()`，`AddTask()` 仅作为兼容包装。
- `SqlConnLease` 管理 MySQL 连接获取与归还，`MySqlResult` 管理查询结果释放；旧 `SqlConnRAII(MYSQL**)` 已删除。
- `SqlConnPool::ClosePool()` 做成幂等，初始化失败路径更清晰。
- `HeapTimer` 改用 `steady_clock` / `std::chrono::milliseconds`，新增 `Add/Adjust/Tick/NextTimeout` 接口。
- `HttpRequest` 移除 MySQL 依赖，回到纯协议解析；header key 按大小写不敏感处理。
- `HttpResponse` 使用 `MappedFile` 管理 mmap 生命周期，静态响应 header 统一为 `Content-Type` / `Content-Length`。
- `WebServer` 的 `srcDir_` 从 `strdup/free` 改为 `std::string`，线程池和 event loop 初始化改为 `make_unique`。
- `Epoller` 改用 `epoll_create1(EPOLL_CLOEXEC)`，并处理 `EINTR`。
- 文档已同步更新：总 README、架构说明、HTTP/pool/timer/test 模块说明。

## 验证

已通过：

```bash
cmake --build build-cmake -j
./build-cmake/test_runner
git diff --check
```

端到端冒烟已通过：

```bash
./build-cmake/oj_client --user demo --problem 2
```

冒烟结果包含：

```text
GET /api/problems -> 200 OK
POST /api/login -> 200 OK
POST /api/submit -> {"status":"AC","detail":"accepted"}
```

## 保留边界

- 不引入大型 HTTP 框架，继续保留手写 parser 的学习展示价值。
- 不把 Reactor 改成完整多 Reactor 架构。
- 不把 OJ 评测拆到异步 job queue，这属于后续业务架构演进。
- 不替换 MySQL client 库。
- 不引入第三方 JSON 库。

## 后续建议

- 给 `EventLoop` 增加跨线程任务队列，让 fd 状态变更回到 loop 线程。
- 用 `WebServerConfig` 替代 `WebServer` 长参数构造函数。
- 将连接表、timer callback、worker task 的生命周期关系继续收紧。
- 给 HTTP parser 增加更明确的 `NeedMore` / `Ok` / `BadRequest` 结果类型。
- 拆分 OJ judge 队列，避免评测同步占用 HTTP worker。
