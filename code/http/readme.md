## HTTP 模块

该模块负责 HTTP 请求解析、路由分发与响应生成。

主要文件：
- httprequest: 解析请求行、头部、表单数据
- httpresponse: 静态资源响应，使用 RAII 管理映射文件生命周期
- router: API 路由注册与分发

约束：
- 仅处理协议与路由，不包含业务逻辑
- HttpRequest 不依赖 MySQL 或 OJ 业务
- Header key 按大小写不敏感处理
- 业务逻辑通过 Router 调用 App 层服务
