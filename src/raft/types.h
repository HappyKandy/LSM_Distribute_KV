#pragma once

#include <cstdint>
#include <string>

namespace minikv {
namespace raft {

using NodeId = uint64_t;//节点 ID, 区分集群中的不同节点,"谁在参与共识？"
using Term = uint64_t;//任期, 标识 Raft 的任期,"现在处于第几轮周期选举？"
using LogIndex = uint64_t;//日志索引	标识日志在日志序列中的位置,"日志记录排在什么位置？"

enum class Role {
  kFollower = 0,//跟随者：被动接收 Leader 的日志复制和心跳请求，参与选举，但不主动发起选举。
  kCandidate = 1,//候选者：当节点发现 Leader 失联、选举超时后，发起新一轮选举，争取成为 Leader。
  kLeader = 2,//领导者：负责接收客户端写请求、向其他节点复制日志，并推动日志提交。
};

inline const char* RoleName(Role r) {
  switch (r) {
    case Role::kFollower:
      return "Follower";
    case Role::kCandidate:
      return "Candidate";
    case Role::kLeader:
      return "Leader";
  }
  return "?";
}

struct LogEntry {//Raft 日志条目
  Term term = 0;//创建这条日志时 Leader 所处的任期
  std::string command;//实际执行的命令
};

struct Snapshot {//Raft 快照，用于日志压缩和状态恢复
  LogIndex last_included_index = 0;//快照包含到哪一条日志。
  Term last_included_term = 0;//快照包含的最后一条日志所在的任期。
  std::string data;//快照的实际数据，通常是应用状态的序列化表示。
};

}  // namespace raft
}  // namespace minikv
