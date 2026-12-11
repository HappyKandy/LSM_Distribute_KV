#pragma once

#include "minikv/status.h"
#include "raft/types.h"

#include <string>
#include <vector>

namespace minikv {
namespace raft {

class RaftStorageInterface {//抽象类(都是虚函数)，不能直接实例化。
 public:
  virtual ~RaftStorageInterface() = default;
  virtual Status Load(Term* term/*当前持久化的任期*/, NodeId* voted_for/*当前任期投票给的节点ID*/,
                      LogIndex* log_base_index/*当前日志序列的第一个索引基准*/, Term* log_base_term,/*第一个索引对应的任期*/
                      std::vector<LogEntry>* entries,/*所有Raft日志条目的集合*/
                      LogIndex* commit_index/*已提交日志的最大索引*/, LogIndex* last_applied,/*已经应用到状态机的最大索引*/
                      Snapshot* snapshot/*已保存的快照*/) = 0;//加载 Raft 状态，包括任期、投票信息、日志、提交索引、应用索引和快照。可用于恢复整个 Raft 状态
 
  //保存 Raft 关键状态，包括任期、投票信息、日志、提交索引和应用索引。可用于持久化 Raft 状态，以便在节点重启或崩溃后恢复。
  virtual Status SaveHardState(Term term, NodeId voted_for,
                               LogIndex commit_index,/*提交上去的日志的最大索引*/
                               LogIndex last_applied/*已经应用到状态机的最大索引*/) = 0;

  virtual Status SaveLog(LogIndex log_base_index, Term log_base_term,/*日志起始位置对应的任期。*/
                         const std::vector<LogEntry>& entries/*要保存的日志条目集合*/) = 0;
  virtual Status SaveSnapshot(const Snapshot& snapshot) = 0;
};

// File-backed implementation of the Raft persistence interface.
class RaftStorage : public RaftStorageInterface {
 public:
  explicit RaftStorage(std::string dir);//把Raft数据存在对应的路径下

  const std::string& dir() const { return dir_; }

  Status EnsureDir();

  Status Load(Term* term, NodeId* voted_for, LogIndex* log_base_index,
              Term* log_base_term, std::vector<LogEntry>* entries,
              LogIndex* commit_index, LogIndex* last_applied,
              Snapshot* snapshot) override;

  Status SaveHardState(Term term, NodeId voted_for, LogIndex commit_index,
                       LogIndex last_applied) override;

  Status SaveLog(LogIndex log_base_index, Term log_base_term,
                 const std::vector<LogEntry>& entries) override;
  Status SaveSnapshot(const Snapshot& snapshot) override;

 private:
  //Raft持久化文件有三个，各自有一个路径
  std::string HardStatePath() const { return dir_ + "/hard_state"; }
  std::string LogPath() const { return dir_ + "/raft.log"; }
  std::string SnapshotPath() const { return dir_ + "/snapshot"; }
  std::string dir_;
};

}  // namespace raft
}  // namespace minikv
