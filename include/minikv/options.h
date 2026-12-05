#pragma once

#include <cstddef>
#include <optional>
#include <string>

namespace minikv {

// 创建数据库的时候，使用的全局配置选项
struct Options {
  // MemTable 近似内存上限（字节），超过后转为 Immutable 并由后台 Flush 成 SSTable。
  //LSM，log structured merge-tree，日志结构合并树，是一种用于存储大量数据的高性能数据结构。
  //LSM的核心思想是将写入操作先记录在内存中的 MemTable 中，当 MemTable 达到一定大小时，将其转换为不可变的 Immutable MemTable，
  // 并将其刷新（Flush）到磁盘上形成 SSTable（Sorted String Table）。这种设计可以显著提高写入性能，同时通过后台合并（Compaction）操作来优化读取性能。
  size_t write_buffer_size = 4 * 1024 * 1024;//4MB

  // Size-Tiered：同一大小分桶内 SST 数量达到该阈值则合并。
  size_t compaction_trigger = 4;//文件合并触发阈值。compaction:合并。LSM 引擎中的磁盘文件合并操作

  // 为 true 时不自动 Compaction（测试可用）。进行 Benchmark（基准测试）时，我们想单独测量 Flush 的速度，不希望后台 Compaction 干扰测试结果，就可以设置为 true。
  bool disable_auto_compaction = false;

  // 写 WAL（Write-Ahead Log，预写日志） 后是否立刻 fsync。true 更安全，false 吞吐更高。
  //把数据交给操作系统写入文件，并不意味着数据已经真正持久化到磁盘。操作系统通常会使用页缓存（Page Cache），暂时缓存一部分写入内容。想要持久化，就必须写入磁盘
  bool sync = true;//sync:同步。fsync:文件系统同步(file sync)。写入 WAL 后是否立刻将数据同步到磁盘，保证数据的持久性。

  // 以下配置选项主要用于数据库初始化、测试隔离等场景
  // 若目录不存在则创建。
  bool create_if_missing = true;//如果数据库目录不存在，是否允许自动创建。

  // 若目录已存在则报错（用于测试隔离）。
  bool error_if_exists = false;//如果数据库目录已经存在，是否应当报错。如果为false:直接打开，无需报错，
};

struct ReadOptions {
  // 预留扩展位（如 snapshot）。预留扩展接口的工程设计。
};

// 灵活的单次写入是否sync的选项
//我们这里需要表达三种情况：1. 用户明确要求同步。2. 用户明确要求不同步。3. 用户根本没有指定，使用全局配置。optional有三种语义状态：true,flse,nullopt。nullopt表示没有指定，使用全局配置。
struct WriteOptions {
  // 未设置时使用 Options::sync；设置后仅覆盖当前写操作。
  std::optional<bool> sync;
};//允许某一次写入**临时**覆盖全局数据库配置，而不改变其他写入操作。

}  // namespace minikv
