# WebServer 静态页压测

数字全部来自 2026-11-25 在本机 WSL 里实际跑出的 wrk 输出和 `/proc` 采样。原始记录在 `bench/results/`，三次结果的中位数汇总在 `bench/results/summary.txt`。中位数按指标各自排序后取中间一次，不是同一次运行的一组数。

## 结果

主矩阵：`OPEN_LOG=0`，线程池 `THREAD_NUM=6`（另有 1 个 Reactor 主线程），wrk `-t 8`，`GET http://127.0.0.1:1316/index.html`。keep-alive 组带 `-H "Connection: keep-alive"`，短连接组带 `-H "Connection: close"`。每档先预热 5 秒，再测 3 次 30 秒，`--latency`。非 2xx 都是 0，socket 的 connect/read/write 错误都是 0。

| 场景 | QPS 中位 | 三次 QPS | p50 | p75 | p90 | p99 | Transfer/sec 中位 | timeout 中位（三次） |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| keep-alive -c 100 | 41444.73 | 39764.60 / 41525.80 / 41444.73 | 2.21 ms | 2.41 ms | 2.71 ms | 4.63 ms | 13.08MB | 0（0/0/0） |
| keep-alive -c 1000 | 38597.74 | 39412.28 / 38079.71 / 38597.74 | 24.37 ms | 25.44 ms | 28.27 ms | 43.54 ms | 12.18MB | 46（20/46/85） |
| keep-alive -c 5000 | 39101.28 | 39101.28 / 39126.32 / 38519.56 | 111.56 ms | 115.70 ms | 124.28 ms | 163.79 ms | 12.34MB | 341（449/302/341） |
| close -c 100 | 29496.69 | 27813.53 / 30125.83 / 29496.69 | 0.370 ms | 0.477 ms | 0.646 ms | 99.94 ms | 8.27MB | 0（0/0/0） |
| close -c 1000 | 31818.30 | 31985.90 / 31389.11 / 31818.30 | 18.90 ms | 21.19 ms | 23.17 ms | 167.32 ms | 8.92MB | 49（42/49/119） |

`close -c 100` 的 p50/p75/p90 在 wrk 里是微秒。上表已除以 1000。例如第二次原始行是 `50%  370.00us`，三次 p50 为 377.00us、370.00us、367.00us，中位数 370.00us。

线程池对比，同一条 URL，keep-alive，`-c 1000`，`-t 8`，`OPEN_LOG=0`。6 线程那一行就是上面的 keep-alive -c 1000。

| 线程池 | 进程线程数中位 | QPS 中位 | p50 | p75 | p90 | p99 | Transfer/sec 中位 | timeout 中位（三次） | 服务器 CPU 中位 | 整机 CPU 中位 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | 2 | 11793.05 | 73.14 ms | 75.39 ms | 80.47 ms | 99.63 ms | 3.72MB | 80（139/80/0） | 109.96% | 6.27% |
| 4 | 5 | 35114.51 | 26.47 ms | 27.55 ms | 29.27 ms | 43.78 ms | 11.08MB | 95（95/73/115） | 405.33% | 23.01% |
| 6 | 7 | 38597.74 | 24.37 ms | 25.44 ms | 28.27 ms | 43.54 ms | 12.18MB | 46（20/46/85） | 534.77% | 30.63% |
| 8 | 9 | 36118.40 | 25.24 ms | 26.53 ms | 28.72 ms | 44.39 ms | 11.40MB | 64（80/2/64） | 582.71% | 33.31% |

进程 CPU 是单核百分比，可以超过 100。整机 CPU 是 `/proc/stat` 合计行的利用率，100% 表示 20 个逻辑核都忙。线程数来自 `/proc/<pid>/status` 的 `Threads`，中位值等于线程池加 1 个主线程。

日志开关对照，keep-alive，`-c 100`，线程池 6。`OPEN_LOG=1` 时进程线程数中位是 8（多一个写日志线程）。

| OPEN_LOG | QPS 中位 | 三次 QPS | p50 | p99 | Transfer/sec 中位 | timeout 三次 |
| --- | --- | --- | --- | --- | --- | --- |
| 0 | 41444.73 | 39764.60 / 41525.80 / 41444.73 | 2.21 ms | 4.63 ms | 13.08MB | 0/0/0 |
| 1 | 41785.46 | 41785.46 / 41861.23 / 38009.82 | 2.20 ms | 6.41 ms | 13.19MB | 0/10/0 |

`OPEN_LOG=1` 的三次 p99 是 4.85 ms、85.47 ms、6.41 ms，中位数 6.41 ms。

资源采样（每秒一次，再对三次运行的中位数取中位数）：

| 场景 | loadavg 1 分钟中位 | 整机 CPU 中位 | 服务器 CPU 中位 | wrk CPU 中位 | other_cores 中位 | RSS 中位 |
| --- | --- | --- | --- | --- | --- | --- |
| keep-alive -c 100 | 4.680 | 31.64% | 548.76% | 79.96% | 0.029 | 20320 KiB |
| keep-alive -c 1000 | 6.070 | 30.63% | 534.77% | 74.97% | 0.038 | 24560 KiB |
| keep-alive -c 5000 | 6.480 | 32.11% | 546.73% | 63.44% | 0.278 | 42480 KiB |
| close -c 100 | 7.590 | 33.75% | 498.77% | 161.93% | 0.147 | 33920 KiB |
| close -c 1000 | 4.960 | 34.15% | 518.29% | 154.43% | 0.149 | 22080 KiB |
| 线程池 1，-c 1000 | 3.420 | 6.27% | 109.96% | 12.99% | 0.028 | 24320 KiB |
| 线程池 4，-c 1000 | 4.000 | 23.01% | 405.33% | 45.98% | 0.064 | 24640 KiB |
| 线程池 8，-c 1000 | 7.560 | 33.31% | 582.71% | 77.97% | 0.042 | 24640 KiB |
| OPEN_LOG=1，-c 100 | 6.930 | 31.43% | 546.26% | 79.96% | 0.018 | 20480 KiB |

`other_cores` = 整机忙碌核数 − 服务器核数 − wrk 核数。它接近 0 表示这段时间的 CPU 基本是这次压测自己的。

## 环境

记录在 `bench/results/env.txt`，采样时刻 2026-11-25T20:42:33+08:00。

- CPU：`Intel(R) Core(TM) Ultra 7 255HX`，`lscpu` 显示 `CPU(s): 20`，`Thread(s) per core: 1`，`Core(s) per socket: 20`。Hypervisor 是 Microsoft，虚拟化类型 full。
- 系统：WSL2，`Linux LAPTOP-3L15R6CM 6.6.87.2-microsoft-standard-WSL2 #1 SMP PREEMPT_DYNAMIC Thu Jun  5 18:30:46 UTC 2025 x86_64`。
- 内存：`MemTotal: 8129704 kB`。当时 `MemAvailable: 6839796 kB`。Swap 2097152 kB，全部空闲。
- 编译器：`g++ (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0`，CMake 3.28.3。
- 编译：`cmake -S . -B build-bench -DCMAKE_BUILD_TYPE=Release`。缓存里 `CMAKE_CXX_FLAGS_RELEASE=-O3 -DNDEBUG`。实际编译命令包含 `-O3 -DNDEBUG -std=c++20`。二进制是 `build-bench/server`，没有覆盖 `build/` 和 `build-cmake/`。
- 压测工具：wrk `debian/4.1.0-4build2 [epoll]`。本机没有 sudo，用 `apt-get download` 后 `dpkg -x` 解到 `~/.local`。运行依赖 `LD_LIBRARY_PATH=$HOME/.local/lib` 里的 `libluajit-5.1.so.2`。
- 文件描述符：软硬限制都调到 1048576。`-c 5000` 没有被 `ulimit -n` 挡住。
- 内核参数实测：`somaxconn=4096`，`tcp_max_syn_backlog=512`，本地端口 `32768 60999`，`tcp_fin_timeout=60`，`tcp_tw_reuse=2`。
- `pidstat` 不在 PATH 里。CPU 和内存用每秒读取 `/proc/stat`、`/proc/<pid>/stat`、`/proc/<pid>/status` 和 `/proc/loadavg`。`CLK_TCK=100`。

服务器监听 `0.0.0.0:1316`。工作目录是仓库根，静态目录是 `resources/`。`resources/index.html` 为 210 字节。curl 收到 `HTTP/1.1 200 OK`，`Content-Length: 210`，正文与文件一致。`/` 和 `/index.html` 的正文也一致。响应头文件 `curl_index_keepalive.hdr` 为 121 字节，其中有 `Connection: keep-alive` 和 `Keep-Alive: max=6, timeout=120`。不带 `Connection` 头的 curl 得到 `Connection: close`。

MySQL 使用已经存在的容器 `webserver-mysql`（`docker start`），没有执行 `scripts/reset_db.sh`。启动前 `problems` 表行数是 2。静态页不查库，但进程启动时会建 12 条连接，连不上就不会监听。OJ 的 Docker worker 没有启动；`DockerPool::Init` 只保存容器名。

## 方法

默认构造参数是端口 1316、ET、空闲超时 60000 ms、线程池 6、日志开启、级别 1、异步队列 1024。`code/main.cpp` 增加了两个环境变量，不设置时与原来的硬编码相同：

- `THREAD_NUM`：线程池大小。
- `OPEN_LOG=0`：不调用 `Log::init`。其它值仍然开启日志。

主矩阵使用 `OPEN_LOG=0`。`LOG_BASE` 在每条日志后调用 `flush()`，异步模式下仍会 `fflush`。连接建立和关闭打 INFO。请求路径只有 DEBUG，默认级别 1 不会打。因此 keep-alive 稳态几乎不写日志。上面的开关对照也说明 `-c 100` 的 QPS 中位数是 41444.73（关）和 41785.46（开）。

wrk 4.1.0 的请求模板会加 `Host`，二进制里的格式串旁边没有默认 `Connection`。这个服务器的 `HttpRequest::IsKeepAlive()` 只在头里显式出现 `keep-alive` 且版本为 HTTP/1.1 时返回真。所以 keep-alive 组显式加了头。

`listen(fd, 6)` 的 backlog 是 6。`-c 5000` 的三次运行在大约第 2 秒时，本机端口 1316 上的 ESTAB 数量是 2925、2853、3135。同一组 socket timeout 是 449、302、341。5000 个连接没有全部保持住。`-c 100` 的 8 秒探针在第 3 秒数到 100 个 ESTAB（`probe_established_sport_1316=100`）。30 秒正式运行第 2 秒的快照通常低于 `-c`，因为连接还在建立。

响应头写着 `Keep-Alive: max=6`，代码里没有按请求次数关闭连接。keep-alive `-c 100` 的中位运行有 1243686 个请求，探针时服务器侧是 100 条连接。

## 干扰

空载基线在持锁、服务器已起来、wrk 尚未开始时采 15 秒。

第一次基线（20:42:34，主矩阵用）：load1 中位 1.230，整机 CPU 中位 0.17%，`other_cores` 中位 0.035。load1 高于当时的 CPU 利用率，1 分钟均值还带着更早的可运行任务。

重跑基线（21:06:50）：load1 中位 0.145，整机 CPU 中位 0.10%，`other_cores` 中位 0.020，`other_cores` 最大 0.220。

判定规则（`bench/check_interference.py`）：

- `other_cores` 中位数大于 1.5
- 至少 3 个一秒样本的 `other_cores` 大于 1.5
- load1 中位数高于本次基线 10 以上

主矩阵当时还没有第三条。跑完后检查采样，下面几段有外部 CPU，但中位数规则没触发：

- `close_c1000` 第一次的 run1 有 4 个样本 `other_cores > 1.5`，最大 7.049，整机 CPU 最大 67.28%。run2 有 5 个，最大 8.515，整机 CPU 最大 73.44%。
- 线程池 1 的第一次 run1 有 3 个样本，最大 6.711，整机 CPU 最大 40.20%。
- `close -c 100` 的 run1、run3 各有 1 个样本（2.014 和 2.434），没有重跑。

21:06:50 到 21:10:22 重跑了 `close -c 1000` 和线程池 1。两次的 burst 计数都是 0，`other_cores` 中位分别是 0.149 和 0.028。正文表格用的是重跑结果。第一次原始目录保留为 `close_c1000_interfered1` 和 `thr1_c1000_interfered1`。第一次的 QPS 中位数分别是 28874.34 和 11544.77。

其余档的 `other_cores` 中位数都小于 0.3，没有重跑。压测期间 load1 会升到数点几，那是服务器线程和 wrk 线程自己造成的，对应的 `other_cores` 仍接近 0。

主矩阵墙钟时间 20:42:33 到 20:57:40。两次持锁都在 25 分钟以内。测完后 1316 没有监听套接字。

## 观察

keep-alive 的 QPS 从 `-c 100` 的 41444.73 到 `-c 1000` 的 38597.74、`-c 5000` 的 39101.28，吞吐停在大约 3.9 万。延迟随连接数上升。6 线程时服务器 CPU 大约 535%–550%，整机大约 31%。20 个逻辑核没有占满。

线程池从 1 到 4，QPS 从 11793.05 到 35114.51。4 到 6 是 35114.51 到 38597.74。8 线程是 36118.40，低于 6 线程，服务器 CPU 升到 582.71%。主线程单独跑 `epoll_wait`，工作线程只处理读写。

短连接 `-c 100` 的 QPS 中位数 29496.69，低于 keep-alive 的 41444.73。它的 p50 是 0.370 ms，p99 是 99.94 ms。keep-alive 的 p50 是 2.21 ms，p99 是 4.63 ms。短连接的 wrk CPU 中位是 161.93%，keep-alive `-c 100` 是 79.96%。

`-c 5000` 的 RSS 中位 42480 KiB，`-c 100` keep-alive 是 20320 KiB。

## 局限

- 流量在 WSL2 的回环上，wrk 和服务器是同一台机器上的进程。
- 页面只有 210 字节正文。curl 保存的 keep-alive 响应头是 121 字节。
- `-c 5000` 没有形成 5000 条 ESTAB。backlog 为 6，并且有几百个 socket timeout。这组数字是在把 listen backlog 提高到 1024 的修复之前测的。
- wrk 没有传 `--timeout`，用的是它自己的默认超时。超时个数写在每次的 `runN.txt` 里。
- 第 2 秒的 `ss` 快照不是整个 30 秒的并发峰值。
- `close -c 100` 有两个孤立的 1 秒外部 CPU 样本，该组没有重跑。
- 日志文件 `log/2026_11_25.log` 在日志开启那组结束时是 1565 行、104886 字节。测试前没有记大小，这个数是文件当时的总量。

## 代码改动

只有 `code/main.cpp`：读取 `THREAD_NUM` 和 `OPEN_LOG`。默认仍是线程池 6、日志开启。构建目录 `build-bench/` 不入库。
