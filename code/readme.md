# code 目录说明

该目录包含 WebServer 的核心实现，按模块分层组织：

- net: 事件循环、接入层与连接管理
- http: 解析、路由、响应生成
- oj: Mini OJ 业务逻辑与评测流程
- server: Reactor 服务编排
- pool: 线程池与数据库连接池
- timer: 定时器实现
- log: 异步日志

当前 `/oj` 页面对应的业务接口位于 `code/http/router.cpp`，账号和 OJ 业务实现位于 `code/oj/ojservice.cpp`。建议只在对应层添加功能，避免跨层耦合。
