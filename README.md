# MiniKV

MiniKV 是一个用 C++17 实现的键值存储练习项目。当前版本提供可嵌入的单机 LSM 引擎、本地命令行工具、TCP RPC 通信层和 Raft 复制。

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

测试覆盖内存表、WAL、SSTable、Flush、Compaction、并发读写和崩溃恢复。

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

可以单独运行 RPC 测试，观察本机回环地址上的 `Ping/Pong`、并发客户端以及测试服务端对 KV 请求的应答。KV 和 Raft 的消息格式也在本阶段验证，实际的分布式服务将在后续接入。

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

当前通过测试驱动三节点。独立节点入口、远程 KV 和分片服务将在下一阶段接入。

## WAL 查看与基准测试

运行测试后，可以读取 `test_wal_dump` 生成的示例日志。基准测试建议使用 Release 构建。

```bash
./build/minikv_wal_dump ./build/testdata/wal_dump/demo.log
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-release --target minikv_bench --parallel
./build-release/minikv_bench --ops 5000 --value-bytes 100 --db ./build-release/bench-data
```
