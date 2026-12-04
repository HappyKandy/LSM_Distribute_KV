# MiniKV

MiniKV 是一个用 C++17 实现的键值存储练习项目。当前实现了内存表和写前日志（WAL），可以将一批键值操作写入日志，再从日志中读回。

## 当前功能

- `Status` 和 `Slice` 提供错误状态与字节视图。
- `Arena` 分配内存，`SkipList` 提供有序插入和查找。
- `MemTable` 使用内部键记录版本和删除标记。相同用户键按序列号从新到旧排序。
- `Env` 封装 WAL 与测试使用的 POSIX 文件操作。
- `WriteBatch` 编码带序列号的 `Put` 和 `Delete`。WAL 给每条记录加上长度和 CRC32C 校验，供读取时检查。

## 构建与测试

在 Linux 或 WSL 中安装 CMake 3.16 或更高版本，以及支持 C++17 的编译器。在仓库根目录运行：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --parallel
(cd build && ctest --output-on-failure)
```

`test_skiplist` 和 `test_memtable` 验证内存表，`test_wal` 和 `test_wal_dump` 验证日志写入、读回及批次解码。

## 查看 WAL

运行测试后，`test_wal_dump` 会生成一个包含两条 `Put` 和一条 `Delete` 的示例日志。在仓库根目录运行：

```bash
./build/minikv_wal_dump ./build/testdata/wal_dump/demo.log
```
