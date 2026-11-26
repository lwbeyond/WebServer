# 已知缺陷

这里记录 Epoller、EventLoop、HeapTimer、SqlConnPool、ThreadPool，以及服务器如何使用它们时暴露出来的问题。下面每一条都标了 FIXED（commit）或 NOT FIXED（原因）。原来的 `DISABLED_KnownBug_` 用例已经改成普通回归测试，默认会跑。

`Epoller(0)` 和 `ThreadPool(0)` 不再依赖 `assert`。容量和线程数被夹到至少 1，Debug 和 Release 走同一条已定义行为。

## 构建器注意

- 状态：FIXED `defaae6`
- 原问题：`.gitignore` 的 `log/` 没有前导斜杠，任意目录下的 `log` 都被忽略，`code/log/` 进不了仓库，新克隆编不过 `server`。
- 现况：规则改成仓库根的 `/log/`（以及 `/build/`、`/bin/`、`/oj_tasks/`）。`code/log/log.h`、`code/log/log.cpp`、`code/log/blockqueue.h` 已跟踪。`test/unit/log/log.h` 仍是桩，继续跟踪。

## 模块缺陷（有单测）

### 1. Adjust 把超时改短不会上浮

- 位置：`code/timer/heaptimer.cpp:95`
- 说明：`Adjust` 改写 `expires` 之后只调用 `siftdown_`。节点需要变成更早到期时，应当像 `Add` 那样在下沉失败后再 `siftup_`。它会停在更晚的父节点下面，`Tick` / `NextTimeout` 只看堆顶，这个已到期的定时器再也不会被看到。
- 触发与影响：`WebServer::ExtendTime_`（`code/server/webserver.cpp:178`）每次都把到期时间重新设成“从现在起一整段 `timeoutMS_`”，默认 60000ms，只走变长路径，所以当前请求路径碰不到。任何把某个 fd 的超时改短的调用都会让空闲连接关不掉。
- 严重性：medium
- 建议：`siftdown_` 返回 false 时再 `siftup_`，与 `Add` 的已有结点分支一致。
- 测试：`HeapTimerTest.AdjustEarlierRestoresHeapOrder`（已重新启用）
- 状态：FIXED `31e709c`。`Adjust` 在 `siftdown_` 没有移动节点时再 `siftup_`。

### 2. 仍有连接借出时再次 Init，旧句柄进入新池

- 位置：`code/pool/sqlconnpool.cpp:24`（`Init` 先 `ClosePool`），`code/pool/sqlconnpool.cpp:97`（`FreeConn` 在池已重新打开时入队）
- 说明：`ClosePool` 只关闭队列里的连接，借出的 `MYSQL*` 还活着。`Init` 建好新池之后，旧租约 `FreeConn` 发现 `isClosed_ == false`，把旧句柄推进新队列并 `sem_post`。空闲数会大于新的 `MAX_CONN_`。
- 触发与影响：`WebServer` 构造函数里只 `Init` 一次，正常启动不会碰到。再次 `Init`（重连、改配置）时如果业务线程还拿着 `SqlConnLease`，后续 `GetConn` 会交出上一代连接。
- 严重性：high
- 建议：给池加世代号；`FreeConn` 发现句柄不属于当前世代就 `mysql_close`，不要入队。
- 测试：`SqlConnPoolTest.ReInitWhileLeasedDropsStaleHandle`（已重新启用）
- 状态：FIXED `b28fe70`。`FreeConn` 记下借出时的 `generation_`；世代不符就 `mysql_close`，不入新队列。

### 3. ClosePool 销毁仍有等待者的信号量

- 位置：`code/pool/sqlconnpool.cpp:67`（无锁读 `isClosed_`），`code/pool/sqlconnpool.cpp:71`（`sem_wait`），`code/pool/sqlconnpool.cpp:115`（`sem_destroy`）
- 说明：`GetConn` 先看 `isClosed_`，再阻塞在 `sem_wait`。`ClosePool` 把池标成关闭后直接 `sem_destroy`，没有把等待者叫醒。POSIX 规定销毁仍有等待者的信号量是未定义行为；glibc 上等待者不再返回。
- 触发与影响：池被拿空时，业务线程停在 `SqlConnLease` / `GetConn`。`WebServer::~WebServer`（`code/server/webserver.cpp:61`）会 `ClosePool`。进程退出时这个线程不回来，析构卡住。
- 严重性：high
- 建议：在持锁下标记关闭，按等待者数量 `sem_post`，等他们全部离开后再 `sem_destroy`。或者改成条件变量，并在 `sem_wait` 返回后重新检查 `isClosed_`。
- 测试：`SqlConnPoolTest.ClosePoolUnblocksWaitingGetConn`（已重新启用；仍在子进程里复现）
- 状态：FIXED `3e24763`。等待改成互斥锁加条件变量。`ClosePool` 置 `isClosed_` 后 `notify_all`，`GetConn` 醒来返回 `nullptr`。不再销毁仍有等待者的信号量。

### 4. 重复 FreeConn 把同一个 MYSQL* 发给两个调用者

- 位置：`code/pool/sqlconnpool.cpp:97`
- 说明：`FreeConn` 不记录句柄是否已经在队列里。对同一个指针再还一次，队列和信号量各加一。两次 `GetConn` 拿到同一块连接，两个线程会同时用它。
- 触发与影响：`SqlConnLease` 正常路径只还一次。竞态下若关闭逻辑把同一连接还两次（见下面“主线程定时器与工作线程同时 Close”），OJ 查询会并发使用同一个 `MYSQL*`，libmysqlclient 的连接对象不是线程安全的。
- 严重性：high
- 建议：用集合记住已借出的指针；重复 `FreeConn` 直接忽略。
- 测试：`SqlConnPoolTest.DoubleFreeDoesNotAliasHandles`（已重新启用）
- 状态：FIXED `aa7928a`。`lent_` 只含当前借出的指针；不在集合里的 `FreeConn` 直接忽略。

### 5. NextTimeout 把超大延迟截成 0

- 位置：`code/timer/heaptimer.cpp:127`
- 说明：剩余时间是 `int64` 毫秒，被 `static_cast<int>` 截断。超过 `INT_MAX` 时变成负数，下一行 `if (res < 0) res = 0` 把它当成“立刻到期”。`epoll_wait(0)` 会空转，直到真正到期。
- 触发与影响：`EventLoop::AddTimer` 的参数是 `int`，`WebServer` 的 `timeoutMS_` 也是 `int`（默认 60000），这条服务器路径到不了溢出。直接调用 `HeapTimer::Add(MS)` 且延迟大于约 24.8 天时会触发。
- 严重性：low
- 建议：返回值饱和到 `INT_MAX`，不要把截断出的负数改成 0。或者把 `NextTimeout` 改成 64 位，由调用方再夹到 `epoll_wait` 能接受的范围。
- 测试：`HeapTimerTest.NextTimeoutKeepsLargeDelay`（已重新启用）
- 状态：FIXED `5327464`。剩余时间大于 `INT_MAX` 时返回 `INT_MAX`，不再截成 0。

### 6. Epoller(0) 在 Release 下静默丢事件

- 位置：`code/server/epoller.cpp:9`
- 说明：`events_.size() > 0` 只写在 `assert` 里。Release 编掉 assert 后，`Wait` 用 `maxevents == 0` 调 `epoll_wait`，内核返回 `EINVAL`。已经就绪的 fd 永远报不出来。负数 `maxEvent` 会变成巨大的 `size_t`，构造函数可能直接把内存打满；测试没有去构造负数，避免套件自身崩溃。
- 触发与影响：`EventLoop` 使用默认容量 1024，当前服务器不会传 0。谁要是按“空轮询器”去构造，Debug 会直接中止，Release 会变成忙等失败的 `epoll_wait`。
- 严重性：low
- 建议：`maxEvent <= 0` 时抛异常或让对象处于失败状态，不要依赖 `assert`。
- 测试：`EpollerTest.ZeroCapacityReportsReadyFd`（Debug / Release 都跑，不再是死亡测试）
- 状态：FIXED `f1bdae7`。`maxEvent <= 0` 时 `events_` 的大小夹到 1，`epoll_wait` 的 `maxevents` 不为 0。不靠 `assert` 中止。

### 7. 任务抛异常会 std::terminate

- 位置：`code/pool/threadpool.h:71`
- 说明：`RunWorker_` 直接调用 `task()`。异常逃出 `std::thread` 的入口会 `std::terminate`，整个进程退出，后面的任务也不再执行。
- 触发与影响：`WebServer::OnRead_` / `OnWrite_` 跑在这个池子里。请求处理或 OJ 评测一旦抛出未捕获异常，服务器进程退出，而不是丢掉这一个请求。
- 严重性：high
- 建议：在 `task()` 外包 `try/catch`，记下日志后继续取下一个任务。
- 测试：`ThreadPoolTest.TaskExceptionDoesNotKillWorkers`（已重新启用；仍在子进程里复现）
- 状态：FIXED `ad0c114`。工作循环 `catch` 住异常，写到 stderr，然后继续取下一个任务。

### 8. ThreadPool(0) 在 Release 下悄悄丢任务

- 位置：`code/pool/threadpool.h:18`
- 说明：`threadCount > 0` 只在 `assert` 里检查。Release 下仍然会构造出一个没有工作线程的池，`Submit` 返回 true，任务堆在队列里，析构时不执行就销毁。
- 触发与影响：`main` 里线程数写死为 6。若改成 0，Debug 在启动时中止；Release 下连接能接上，但读和写任务永远不跑，客户端一直等到 60 秒超时。
- 严重性：medium
- 建议：`threadCount == 0` 时抛异常，Release 也要检查。
- 测试：`ThreadPoolTest.ZeroWorkersStillRunTasks`（Debug / Release 都跑，不再是死亡测试）
- 状态：FIXED `c3f2d50`。`threadCount == 0` 时改成 1 个工作线程，任务会执行。不靠 `assert` 中止。

## 服务器用法（审计，未做单测）

这些缺陷在 `WebServer` / `HttpConn` / `Acceptor` / `DockerPool` 里。它们依赖真实连接或缺失的日志模块，不能放进当前这三个模块加线程池的单元测试里。

### 9. 关闭连接时不取消 fd 定时器

- 位置：`code/server/webserver.cpp:131`，定时器登记在 `code/server/webserver.cpp:142`
- 说明：定时器 id 就是连接 fd，回调是 `CloseConn_(&users_[fd])`。`CloseConn_` 只 `DelFd` 再 `close`，堆里的节点还在。fd 被内核复用之前，旧回调会再关一次；`HeapTimer::Add` 对已有 id 会换成新回调，所以复用发生在 `AddTimer` 之后是安全的（`ReplacingTimerIdSuppressesOldCallback` 锁住了这条路径）。复用发生在旧回调触发之前，关的就是新连接。
- 触发与影响：默认空闲超时 60 秒。工作线程还在处理请求（尤其是 `OjService::Evaluate` 同步跑 docker）时，主线程 `GetNextTimeout` 会触发这个回调，把正在用的 fd 关掉。
- 严重性：high
- 建议：给 `HeapTimer` 加一个不执行回调的 `Cancel`，`CloseConn_` 在 `close` 之前按 fd 取消。回调里再核对一代序号，避免 fd 复用后误关。
- 测试：`EventLoopTest.CancelTimerDropsCallback`；`HeapTimerTest.CancelRemovesWithoutCallback`
- 状态：FIXED。`HeapTimer::Cancel` 是 `53cbd6b`（只删除，不跑回调）。`CloseConn_` 在 `DelFd` / `Close` 之前 `CancelTimer`，定时器回调核对 `generation_`，是 `3fedf8e`。

### 10. 主线程定时器回调和工作线程同时操作同一个 HttpConn

- 位置：`code/server/webserver.cpp:181`（工作线程 `OnRead_` / `OnWrite_` / `CloseConn_`），`code/http/httpconn.cpp:86`
- 说明：`HeapTimer` 本身只在主线程上 `Add` / `Adjust` / `Tick`，但它的回调在主线程里调用 `CloseConn_`，与线程池里的 `read` / `write` / `Close` 并发。`HttpConn::Close` 用普通 `bool isClose_` 做检查再 `close(fd_)`，两个线程可以都通过检查，对同一个 fd `close` 两次。第二次 `close` 可能关掉刚被复用的新 fd。`userCount` 也会被减两次。`epoll_ctl`（工作线程 `ModFd` / `DelFd`）和主线程 `epoll_wait` 可以并发，Linux 上系统调用本身安全，但和上面的 fd 生命周期叠在一起就不安全。
- 触发与影响：处理时间超过 `timeoutMS_`（默认 60 秒）就会碰上。OJ 编译加运行的超时大约 5 秒，docker 本身卡住时会超过 60 秒。
- 严重性：high
- 建议：工作线程不要直接 `Close` / `ModFd`。只把结果投回主线程，由事件循环单线程改 epoll 和定时器。`isClose_` 也不能当作跨线程的关闭标志。
- 测试：`HttpConnTest.CloseIsIdempotentAcrossThreads`
- 状态：FIXED `3fedf8e`，采用比“全部 epoll 操作投回主线程”更小的做法。`isClose_` 改为 `std::atomic<bool>`，`Close` 用 CAS，失败的一方直接返回，`userCount` 也是原子的，所以同一个 fd 不会被 `close` 两次。`CloseConn_` 先取消定时器。连接有 `generation_`：旧定时器对不上代数就返回。`EnterFlight` 在 `Submit` 之前，处理中的连接超时或收到 hangup 只 `RequestClose`，等工作线程 `FinishFlight_` 再关。`users_` 声明在 `threadpool_` 前面，析构时工作线程先结束，连接对象还在。没有把每次 `ModFd` 都改成 eventfd 投回主线程：工作线程仍会和主线程的 `epoll_wait` 并发 `epoll_ctl`，Linux 内核自己串行化这个系统调用，`Epoller::events_` 只由主线程的 `Wait` 写。跨过 `OjService::Evaluate` 加一把连接锁会把事件循环堵死，所以没加。

### 11. ET 读循环把“先读到数据再读到 EOF”报成失败

- 位置：`code/http/httpconn.cpp:112`
- 说明：`read` 在 `isET` 时一直读到 `readFd` 返回 `<= 0`，返回值是最后一次的 `len`。对端把请求写完再关闭时，最后一次是 EOF（0）。`OnRead_`（`code/server/webserver.cpp:186`）看到 `ret <= 0` 且 `errno != EAGAIN` 就 `CloseConn_`，缓冲区里已经读到的请求不会进 `process()`。`readFd` 在读到 0 时也不写 `saveErrno`，调用方初始的 0 不等于 `EAGAIN`。
- 触发与影响：默认 `trigMode == 3`，连接是 ET。`curl` 这类发完就关的客户端会丢整个请求，服务器只关掉连接，没有响应。
- 严重性：high
- 建议：累计本次读到的字节数；已经读到数据时返回正数，让 `OnProcess` 先解析，再在下一次读到 EOF 时关闭。
- 测试：`HttpConnTest.EdgeReadKeepsBytesWhenPeerSendsFin`
- 状态：FIXED `c60d13b`。`read` 累加本次字节，`total > 0` 就返回 `total`，下一次读再报告 EOF。

### 12. 非 ET 的部分写会直接关连接

- 位置：`code/server/webserver.cpp:206`，写循环在 `code/http/httpconn.cpp:123`
- 说明：`write` 在非 ET 时，只要剩余字节不大于 10240 就停。`writev` 正常地只写出一部分（返回值大于 0，缓冲区还没空）时，`OnWrite_` 的两个分支都不进：不是写完，也不是 `ret < 0`。函数落到 `CloseConn_`。ET 模式会一直写到 `EAGAIN`，默认 `trigMode == 3` 避开了这条路径；`trigMode` 0 或 2 时连接不是 ET，只要套接字缓冲区一次写不完就会被关掉。
- 触发与影响：水平触发模式下，稍大的响应或发送缓冲区满了就会把还活着的连接关掉，keep-alive 也到不了。
- 严重性：medium
- 建议：`ret > 0 && ToWriteBytes() > 0` 时重新 `ModFd(EPOLLOUT)`，不要关闭。
- 测试：audit only（需要水平触发套接字把一次 `writev` 截断；没有稳定的单测）
- 状态：FIXED `936de8f`。`OnWrite_` 在 `ret > 0` 且还有剩余字节时重新 `ModFd(EPOLLOUT)`。

### 13. EPOLLONESHOT 在任务没重新武装时一直沉默

- 位置：`code/server/webserver.cpp:66`（`connEvent_` 含 `EPOLLONESHOT`），`code/server/webserver.cpp:167`
- 说明：事件交给线程池之后，fd 处于 ONESHOT 卸下的状态，要等 `OnProcess` / `OnWrite_` 里的 `ModFd` 才恢复。`DealRead_` / `DealWrite_` 不看 `Submit` 的返回值。`Submit` 在池已关闭时返回 false，任务没进队列，也就没有人 `ModFd`。Linux 上 `MOD` 会重新检查当前是否可读，所以“卸下期间又来了数据”本身还能在重新武装后看到（`OneShotEdgeRearmReportsPendingData` 锁住了这一点）。缺的是根本没有重新武装的那次。
- 触发与影响：正常运行中 `Submit` 不会失败（队列无上限）。停池和析构交错时，这一个连接再也不进 epoll，只能干等 60 秒定时器。
- 严重性：low
- 建议：`Submit` 返回 false 时在主线程 `DelFd` 并关闭连接，不要把 ONESHOT 的 fd 留在卸下状态。
- 测试：audit only（重新武装后仍能看到积压数据：`EpollerTest.OneShotEdgeRearmReportsPendingData`）。失败的 `Submit` 没有单独的套接字测试。
- 状态：FIXED `3fedf8e`。`DealRead_` / `DealWrite_` 在 `Submit` 返回 false 时 `LeaveFlight` 再 `CloseConn_`。如果不减飞行计数，空闲定时器会看见 `InFlight() > 0` 而不再关闭这条连接。

### 14. ET 的 accept 没有一直收到 EAGAIN

- 位置：`code/server/webserver.cpp:149`，`code/net/acceptor.cpp:68`，`code/net/acceptor.cpp:84`
- 说明：监听 backlog 只有 6。`userCount >= MAX_FD` 时 `SendError_` 之后直接 `return`，ET 循环提前结束，完成队列里剩下的连接要等下一次边缘。`Accept` 不区分 `EAGAIN` 和其他错误：`EMFILE` / `ENFILE` 也当成这一轮结束。水平触发下失败的监听 fd 仍然可读，主循环会空转。
- 触发与影响：连接数顶满或进程 fd 用尽时，默认 ET 模式会把已经排队的连接留到下一次新建连；水平触发则会忙等。
- 严重性：medium
- 建议：只有 `EAGAIN` / `EWOULDBLOCK` 才结束循环；fd 用尽时先丢掉或暂停 accept，不要返回后立刻再等同一个边缘。backlog 提高到常见的 128 或更大。
- 测试：`AcceptorTest.ListenBacklogIsAtLeast1024`（用 `ss` 的 Send-Q），`AcceptorTest.AcceptOnEmptyQueueReturnsEagain`
- 状态：backlog 1024、ET 一直 `accept` 到 `EAGAIN`、`MAX_FD` 时 `continue` 而不是 `return`：FIXED `64e6092`。`EMFILE` / `ENFILE` 时暂停监听 fd：NOT FIXED。这两种错误现在打日志后结束本轮，避免水平触发空转；ET 下已经排在完成队列里的连接要等下一次边缘。正确的暂停需要保留一个备用 fd，或在某条连接关闭后再把监听 fd 加回去，超出这次局部修改。

### 15. DockerPool::Acquire 在池被清空后永久等待

- 位置：`code/oj/dockerpool.cpp:35`
- 说明：等待条件只是 `!ids_.empty()`，不看 `inited_`。`Init` 换成空列表时会把 `inited_` 设为 false 并 `notify_all`，但等待者被叫醒后又因为队列仍空而继续睡。`Acquire` 在未初始化时会返回空串，重新初始化把池关掉之后却不会。
- 触发与影响：评测线程堵在 `Acquire` 上。`OjService::Evaluate`（`code/oj/ojservice.cpp:420`）就在 HTTP 工作线程里同步等容器，这个线程再也不会回到 epoll 重新武装。
- 严重性：high
- 建议：等待条件改成 `!inited_ || !ids_.empty()`；醒来时如果 `!inited_` 就返回空串。
- 测试：`DockerPoolTest.ClosedPoolUnblocksAcquire`，`DockerPoolTest.ReleaseWakesWaitingAcquire`，`DockerPoolTest.AcquireBeforeInitReturnsEmpty`
- 状态：池被 `Init({})` 关掉或本来就没初始化时，等待者被唤醒并得到空串：FIXED `d264bba`。`Release` 在池仍打开时 `notify_one`。池开着但暂时没有空闲容器时，不设短超时：评测任务必须继续等一个正忙的容器，超时会让正常排队失败。

### 16. ToWriteBytes 把 size_t 加进 int

- 位置：`code/http/httpconn.h:42`
- 说明：两个 `iov_len` 相加后截成 `int`。文件大于 2GB 时和可能变成负数，写循环和 `OnWrite_` 的“是否写完”判断都会错。
- 触发与影响：静态资源超过 2GB 时才会出现。当前 `resources/` 里没有这种文件。
- 严重性：low
- 建议：用 `size_t` 返回剩余字节数。
- 测试：没有大于 2GB 的映射用例（不适合放进单元测试）。
- 状态：FIXED `adb865e`。`ToWriteBytes` 返回 `size_t`。大于 2GB 的溢出路径没有单测覆盖。

### 17. GetPort 没有 ntohs

- 位置：`code/http/httpconn.cpp:108`
- 说明：`sin_port` 是网络序，日志里的端口不是主机序。
- 触发与影响：只影响日志里的端口数字，不影响收发。
- 严重性：low
- 建议：`return ntohs(addr_.sin_port);`
- 测试：`HttpConnTest.GetPortReturnsHostOrder`
- 状态：FIXED `94557f9`。

## 已核对、不是缺陷的用法

- `CloseConn_` 先 `DelFd` 再 `close`。Linux 上关闭 fd 也会把它移出 epoll，顺序是对的。
- OJ 路径上的 `SqlConnLease` 都判断了 `if (!conn)`，`GetConn` 返回空不会被解引用。
- `GetUserIdByName` 等查询对用户输入做了 `mysql_real_escape_string`。这不是预编译语句，但是当前这条路径没有把未转义的文本拼进 SQL。
- 默认 ET 下，`HttpConn::write` 会写到 `EAGAIN` 为止；第 12 条只影响非 ET 连接模式。
