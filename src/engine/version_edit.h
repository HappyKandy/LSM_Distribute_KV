#pragma once

#include "engine/dbformat.h"
#include "engine/table.h"
#include "env.h"
#include "minikv/status.h"

#include <memory>
#include <string>
#include <vector>

//MiniKV 的磁盘状态说明书。

//它不负责存储 Key - Value 数据，而是负责记录：数据库当前有哪些 SSTable、使用哪个 WAL、文件编号分配到哪里了。
namespace minikv {
//版本的元数据管理
// 磁盘版本元数据。prev_log_number 在 MemTable 刷盘完成前保留其 WAL。
struct VersionEdit {
  uint64_t next_file_number = 0;//下一个可分配的文件编号。
  SequenceNumber last_sequence = 0;//Internal Key = UserKey + SequenceNumber + ValueType
  uint64_t log_number = 0;//当前正在使用的 WAL 文件编号。
  uint64_t prev_log_number = 0;
  std::vector<uint64_t> sst_numbers;
};

Status SaveManifest(Env* env, const std::string& dbname, const VersionEdit& edit);
Status LoadManifest(Env* env, const std::string& dbname, VersionEdit* edit,
                    bool* found);

}  // namespace minikv
