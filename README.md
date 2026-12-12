# MiniKV

MiniKV 是一个用 C++17 实现的键值存储练习项目。当前版本提供可嵌入的单机 LSM 引擎、TCP RPC、Raft 复制、静态分片和远程 KV 服务。

## 当前功能

- `DB` 接口支持 `Open`、`Put`、`Get`、`Delete` 和 `Close`。
- 写入先通过 `WriteBatch` 追加到带 CRC32C 校验的 WAL，再更新使用跳表的 MemTable。
- 后台 Flush 将冻结的 MemTable 写成 SSTable，Size-Tiered Compaction 合并大小相近的表。
- 重启时按 MANIFEST 打开有效的 SSTable，再重放所需的 WAL。

## 构建与测试

在 Linux 或 WSL 中安装 CMake 3.16 或更高版本，以及支持 C++17 的编译器。在仓库根目录运行：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --parallel
(cd build && ctest --output-on-failure)
```

测试覆盖内存表、WAL、SSTable、Flush、Compaction、并发读写、崩溃恢复、RPC、Raft 复制、分片路由和故障切换。

## 本地数据库

每条命令都会重新打开同一个数据库目录，因此第二条命令可以验证第一次写入在程序退出后仍可读取。

```bash
./build/minikv_cli ./build/demo put user:1 alice
./build/minikv_cli ./build/demo get user:1
./build/minikv_cli ./build/demo delete user:1
./build/minikv_cli ./build/demo get user:1
```

两次 `get` 分别输出 `alice` 和 `(null)`。

## TCP RPC

`src/rpc/` 提供长度前缀分帧、请求和响应的编解码，以及运行在 POSIX Socket 上的客户端和服务器。服务端通过回调处理请求，消息头中的请求 ID 用于关联请求和响应。

可以单独运行 RPC 测试，观察本机回环地址上的 `Ping/Pong`、并发客户端以及测试服务端对 KV 请求的应答。

```bash
(cd build && ctest -R '^test_rpc$' -V)
```

## Raft 复制

`src/raft/` 提供 Leader 选举、心跳、日志复制和多数派提交。已提交的 KV 命令由状态机应用到本地 LSM。Raft 支持持久化、快照恢复、落后副本追赶和 Joint Consensus 成员变更。

`MemoryTransport` 适合用逻辑时钟验证协议。`TcpRaftTransport` 复用上一阶段的 RPC 层，`test_raft_tcp` 会在本机回环地址启动三个 Raft 节点，验证选举、复制和快照追赶。运行：

```bash
(cd build && ctest -R '^test_raft_' --output-on-failure)
(cd build && ctest -R '^test_raft_tcp$' -V)
```

## 分片与远程 KV

`ShardCluster` 按 `hash(key) % 分片数` 静态路由，每个分片独立选举 Leader。复用数据目录时请保持分片数和副本数不变，当前没有自动再均衡。

### 进程内多分片

用 `minikv_cluster_cli` 查看拓扑和键的归属。故障演示在进程内模拟副本隔离、重新选主和恢复追赶。

```bash
./build/minikv_cluster_cli ./build/local-demo --shards 2 --replicas 3 topology
./build/minikv_cluster_cli ./build/local-demo --shards 2 --replicas 3 which user:1
./scripts/demo_failover.sh
```

要通过 TCP 访问集群，在一个终端启动服务。以下配置在同一进程内运行 2 个分片，每个分片有 3 个副本，副本间使用 `MemoryTransport`。服务监听所有 IPv4 接口，请在受信任的开发环境中运行。

```bash
./build/minikv_server ./build/server-data 9000 2 3
```

在另一个终端从仓库根目录执行以下命令。两次读取应分别返回 `alice` 和 `(null)`。用 Ctrl+C 停止服务。

```bash
./build/minikv_remote_cli 127.0.0.1 9000 put user:1 alice
./build/minikv_remote_cli 127.0.0.1 9000 get user:1
./build/minikv_remote_cli 127.0.0.1 9000 delete user:1
./build/minikv_remote_cli 127.0.0.1 9000 get user:1
```

### 独立进程的 Raft 副本

`minikv_node` 每个进程运行一个副本。以下三个进程通过 TCP 组成一个 Raft 组。分别在三个终端执行，每个节点使用独立的数据目录。

```bash
./build/minikv_node 1 ./build/n1 9101 1=127.0.0.1:9101 2=127.0.0.1:9102 3=127.0.0.1:9103
./build/minikv_node 2 ./build/n2 9102 1=127.0.0.1:9101 2=127.0.0.1:9102 3=127.0.0.1:9103
./build/minikv_node 3 ./build/n3 9103 1=127.0.0.1:9101 2=127.0.0.1:9102 3=127.0.0.1:9103
```

选举完成后，用 `minikv_remote_cli` 连接 Leader。可以从上面的读写示例开始，把端口换成 `9101`。如果收到 `not leader`，依次试 `9102` 和 `9103`。客户端不会自动重定向。

## WAL 查看与基准测试

运行测试后，可以读取 `test_wal_dump` 生成的示例日志。基准测试建议使用 Release 构建。

```bash
./build/minikv_wal_dump ./build/testdata/wal_dump/demo.log
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-release --target minikv_bench --parallel
./build-release/minikv_bench --ops 5000 --value-bytes 100 --db ./build-release/bench-data
```

集群基准对比本地引擎、进程内单分片和多分片读写。副本间使用 `MemoryTransport`，结果仅反映单机进程内开销。

```bash
cmake --build build-release --target minikv_cluster_bench --parallel
./build-release/minikv_cluster_bench --ops 2000 --value-bytes 64 --shards 4 --replicas 3 --db ./build-release/cluster-bench
```
