## 连接池与线程池

包含线程池与 MySQL 连接池实现。

- ThreadPool: 负责 IO 读写任务执行，持有 worker 线程并在析构时 join
- SqlConnPool: 负责数据库连接复用
- SqlConnLease: 负责连接获取与归还
- MySqlResult: 负责查询结果释放

注意：
- 使用 RAII 包装获取与释放
- Submit 返回任务是否成功入队，AddTask 仅作为兼容包装
- 避免在业务层直接操作底层连接
