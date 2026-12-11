#pragma once

#include "minikv/db.h"
#include "minikv/status.h"
#include "raft/types.h"
#include "raft/node.h"

#include <string>
#include <map>

namespace minikv {
namespace raft {
//StateMachine 负责执行已经提交的命令。
//这是Raft 与之前单机 LSM 存储引擎之间的连接层。
// 命令编码（写入 Raft log.command）。
// PUT:  "P" + key + '\0' + value
// DEL:  "D" + key
class KvCommand {//KV命令编码
 public:
  static std::string EncodePut(const std::string& key, const std::string& value);
  static std::string EncodeDelete(const std::string& key);

  enum class Kind { kPut, kDelete, kUnknown };

  static Kind Parse(const std::string& cmd, std::string* key, std::string* value);//反向解析
};

// 把已提交命令 Apply 到单机 LSM（非拥有 DB*）。
//KvStateMachine 只是持有一个 DB 指针，并不负责 DB 的生命周期。
class KvStateMachine : public StateMachine {
 public:
  explicit KvStateMachine(DB* db);

  Status Apply(LogIndex index, Term term,
               const std::string& command) override;//应用已提交日志
  Status CreateSnapshot(std::string* data) override;
  Status RestoreSnapshot(const std::string& data) override;//恢复状态机

 private:
  struct ValueState {
    bool deleted = false;
    std::string value;
  };
  DB* db_;//单机 LSM 引擎对外暴露的数据库接口。
  std::map<std::string, ValueState> state_;//内存中维护的 KV 状态，主要用于创建快照。
};

}  // namespace raft
}  // namespace minikv
