# MiniKV

MiniKV 是一个用 C++17 实现的键值存储练习项目。本阶段实现存储引擎的内存表，并提供独立的单元测试。

## 当前功能

- `Status` 和 `Slice` 提供错误状态与字节视图。
- `Arena` 分配内存，`SkipList` 提供有序插入和查找。
- `MemTable` 使用内部键记录版本和删除标记。相同用户键按序列号从新到旧排序。
- `Env` 封装 POSIX 文件操作，供测试基础设施使用。

当前可通过测试程序验证内存表。下一阶段将加入写前日志（WAL）。

## 构建与测试

在 Linux 或 WSL 中安装 CMake 3.16 或更高版本，以及支持 C++17 的编译器。在仓库根目录运行：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --parallel
(cd build && ctest --output-on-failure)
```

`test_skiplist` 验证跳表的有序查找和迭代，`test_memtable` 验证键值读写和删除标记。
