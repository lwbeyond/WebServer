# 单元测试

覆盖 `Epoller`、`EventLoop`、`HeapTimer`、`SqlConnPool` / `SqlConnLease` / `MySqlResult`，以及连接关闭、ET 读、监听 backlog、`DockerPool`。默认运行不连接真实 MySQL。

`sqlconnpool.cpp` 里的 `mysql_*` 符号由 `fake_mysql.cpp` 提供。可通过 `fake_mysql::SetConnectSuccessLimit` 控制成功连接数，并用存活句柄集合发现重复 `mysql_close` 和泄漏。仓库里有 `code/log/`，单元测试和 `server` 都编译它。`test/unit/log/log.h` 仍是空桩，给没落到正式头文件的包含用。

## 构建并运行

在 WSL Ubuntu 中，于仓库根目录执行：

```bash
cmake -S . -B build/unit -DCMAKE_BUILD_TYPE=Debug
cmake --build build/unit -j 16 --target unit_tests
./build/unit/unit_tests
```

`WEBSERVER_BUILD_UNIT_TESTS` 默认 `ON`。关闭时不会拉取 GoogleTest，也不生成 `unit_tests` 目标。现有的 `server`、`oj_client`、`test_runner` 目标保持不变。

CTest：

```bash
ctest --test-dir build/unit --output-on-failure
```

## 回归测试

原来带 `DISABLED_KnownBug_` 的用例已经改成普通测试，默认会跑。`Epoller(0)` 和 `ThreadPool(0)` 也不再是死亡测试。每条缺陷的状态见 [BUGS.md](BUGS.md)。

| 测试 | 覆盖 |
| --- | --- |
| `HeapTimerTest.AdjustEarlierRestoresHeapOrder` | `Adjust` 把超时改短后会上浮。 |
| `HeapTimerTest.NextTimeoutKeepsLargeDelay` | 剩余时间超过 `INT_MAX` 时夹到 `INT_MAX`。 |
| `SqlConnPoolTest.ReInitWhileLeasedDropsStaleHandle` | 再次 `Init` 后，旧租约归还不进新池。 |
| `SqlConnPoolTest.ClosePoolUnblocksWaitingGetConn` | `ClosePool` 叫醒 `GetConn`，返回空指针。子进程里跑。 |
| `SqlConnPoolTest.DoubleFreeDoesNotAliasHandles` | 同一个连接 `FreeConn` 两次不会交出同一块句柄。 |
| `ThreadPoolTest.TaskExceptionDoesNotKillWorkers` | 任务抛异常后工作线程还在。子进程里跑。 |
| `EpollerTest.ZeroCapacityReportsReadyFd` | `Epoller(0)` 仍能报出就绪 fd。 |
| `ThreadPoolTest.ZeroWorkersStillRunTasks` | `ThreadPool(0)` 仍会执行任务。 |

## 可选的 sanitizer

```bash
cmake -S . -B build/unit-asan -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined"
cmake --build build/unit-asan -j 16 --target unit_tests
./build/unit-asan/unit_tests

cmake -S . -B build/unit-tsan -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS="-fsanitize=thread -fno-omit-frame-pointer" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=thread"
cmake --build build/unit-tsan -j 16 --target unit_tests
./build/unit-tsan/unit_tests
```

AddressSanitizer 与 ThreadSanitizer 不能放在同一次链接里。TSan 二进制要用 `setarch x86_64 -R ./unit_tests` 跑。构建时并行不要超过 6。
