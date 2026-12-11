#pragma once

#include "minikv/status.h"
#include "raft/storage.h"
#include "raft/transport.h"
#include "raft/types.h"
#include "rpc/message.h"

#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace minikv {
namespace raft {

struct RaftConfig {
  NodeId id = 0;
  std::vector<NodeId> peers;//初始对等节点列表
  int election_timeout_min_ms = 150;
  int election_timeout_max_ms = 300;
  int heartbeat_interval_ms = 50;//心跳发送间隔
};

using ApplyCallback =
    std::function<void(LogIndex index, Term term, const std::string& command)>;//应用回调函数类型，用于在日志条目被提交后，将其应用到状态机中。

class StateMachine {
 public:
  virtual ~StateMachine() = default;
  // Apply must be idempotent: a crash may cause the last committed entry to be
  // delivered again before its applied index is durably recorded.
  // Apply 函数必须是幂等的：崩溃可能导致最后提交的条目在其应用索引被持久记录之前再次被传递。
  virtual Status Apply(LogIndex index, Term term,
                       const std::string& command) = 0;
  virtual Status CreateSnapshot(std::string* data) {
    (void)data;
    return Status::InvalidArgument("state machine does not support snapshots");
  }
  virtual Status RestoreSnapshot(const std::string& data) {
    (void)data;
    return Status::InvalidArgument("state machine does not support snapshots");
  }
};

// 选举 + 复制 / 提交 + 可选持久化。
class RaftNode {
 public:
  // storage 可为 nullptr（纯内存）；非空则构造时需调用 InitStorage() Load。
  RaftNode(RaftConfig config, RaftTransport* transport,
           RaftStorageInterface* storage = nullptr);//构造时注入配置、通信组件和可选的存储组件。

  Status InitStorage();  // Load；无 storage 则 OK

  NodeId id() const { return config_.id; }
  Role role() const;
  Term current_term() const;//获取当前任期
  NodeId leader_id() const;
  NodeId voted_for() const;//获取当前任期投票给的节点 ID
  LogIndex commit_index() const;//获取已提交的日志索引
  LogIndex last_applied() const;//获取最后应用的日志索引
  LogIndex log_base_index() const;//获取日志基础索引
  LogIndex LastLogIndex() const;//最后的日志索引
  Term LastLogTerm() const;//最后的日志任期

  void SetApplyCallback(ApplyCallback cb);
  Status SetStateMachine(StateMachine* state_machine);

  Status Propose(const std::string& command, LogIndex* index);//向 Raft 集群提交一个新的命令，返回该命令在日志中的索引。
  Status ConfirmLeadership();//确认自己是 Leader，确保在当前任期内有过一次成功的心跳发送。
  Status CreateSnapshot();//创建快照，将当前状态机的状态保存为快照，并将快照持久化到存储中。
  Status ChangeMembership(const std::vector<NodeId>& voters);//配置变更，修改集群成员，voters 为空表示清空集群成员
  std::vector<NodeId> voters() const;//获取当前集群的投票人列表

  void Tick(uint64_t now_ms);//定时器滴答函数，用于处理选举超时和心跳发送等定时任务。
  //每次调用 Tick() 时，会检查当前时间是否超过选举超时时间或心跳发送间隔，并根据节点的角色（Follower、Candidate、Leader）执行相应的操作，如发起选举、发送心跳等。

  rpc::RaftRequestVoteResp OnRequestVote(const rpc::RaftRequestVoteReq& req);
  rpc::RaftAppendEntriesResp OnAppendEntries(const rpc::RaftAppendEntriesReq& req);//	处理心跳和日志复制
  rpc::RaftInstallSnapshotResp OnInstallSnapshot(//接收并安装 Leader 的快照
      const rpc::RaftInstallSnapshotReq& req);

  void SetElectionDeadlineForTest(uint64_t deadline_ms);
  uint64_t election_deadline_ms() const;
  void StepDownForTest(Term term);

  bool GetLogEntryForTest(LogIndex index, LogEntry* out) const;
  LogIndex MatchIndexForTest(NodeId peer) const;
  LogIndex NextIndexForTest(NodeId peer) const;
  void AppendLocalForTest(Term term, const std::string& command);

 private:
  void BecomeFollower(Term term, NodeId leader);//将节点状态设置为 Follower，并更新当前任期和已知的 Leader 节点 ID。
  void BecomeCandidate();
  void BecomeLeader();
  void StartElection(uint64_t now_ms);//发起选举，增加当前任期，投票给自己，并向其他节点发送 RequestVote 请求。
  void ReplicateToPeers();//向所有其他节点发送 AppendEntries 请求，以复制日志条目和心跳。
  bool ReplicateTo(NodeId peer);//向指定的节点发送 AppendEntries 请求，以复制日志条目和心跳。
  Status MaybeAdvanceCommit();//尝试推进提交索引，检查是否有足够的节点确认了日志条目，如果是，则更新提交索引并应用日志条目到状态机。
  Status MaybeApply();//尝试应用日志条目到状态机，检查是否有新的已提交日志条目尚未应用，如果是，则将其应用到状态机，并更新最后应用的日志索引。
  void ResetElectionDeadline(uint64_t now_ms);//重置选举超时时间，生成一个新的随机选举超时时间，并更新 election_deadline_ms_。
  bool HasQuorum(const std::set<NodeId>& acknowledgements) const;//检查给定的确认集合是否构成法定人数（即超过半数的投票人）。
  bool IsVoter(NodeId id) const;//检查给定的节点 ID 是否是当前集群的投票人。
  std::vector<NodeId> PeersUnlocked() const;
  Status ApplyConfiguration(const std::string& command);//应用配置变更命令，将新的集群配置应用到 Raft 节点的状态中。
  Status RebuildConfiguration();//重新构建集群配置，从日志中提取最新的配置，并更新 Raft 节点的状态。
  Term TermAt(LogIndex index) const;//获取指定日志索引的任期，如果索引在日志范围内，则返回对应的任期，否则返回 0。
  const LogEntry* EntryAt(LogIndex index) const;//获取指定日志索引的日志条目，如果索引在日志范围内，则返回指向对应日志条目的指针，否则返回 nullptr。
  LogIndex LastLogIndexUnlocked() const;//获取最后的日志索引，返回日志序列中最后一个日志条目的索引。
  bool IsLogUpToDate(LogIndex cand_last_index, Term cand_last_term) const;//检查候选节点的日志是否至少和当前节点的日志一样新，如果是，则返回 true，否则返回 false。

  Status PersistHardStateUnlocked();//将当前任期、投票信息、提交索引和应用索引持久化到存储中，以便在节点重启或崩溃后恢复 Raft 状态。
  Status PersistLogUnlocked();//将当前日志条目持久化到存储中，以便在节点重启或崩溃后恢复 Raft 日志。
  //Unlocked 通常表示该函数内部不再自行获取互斥锁，而是依赖调用者已经持有锁或拥有安全的访问环境。

  RaftConfig config_;//节点配置
  RaftTransport* transport_;
  RaftStorageInterface* storage_;
  ApplyCallback apply_cb_;//日志应用回调
  StateMachine* state_machine_ = nullptr;
  Status storage_error_;

  mutable std::mutex mu_;//mutable 允许在 const 成员函数中修改指定成员变量
  Role role_ = Role::kFollower;
  Term current_term_ = 0;
  NodeId voted_for_ = 0;//本任期投票给谁
  NodeId leader_id_ = 0;//当前已知的 Leader
  int votes_granted_ = 0;

  std::vector<LogEntry> entries_;
  LogIndex log_base_index_ = 0;
  Term log_base_term_ = 0;
  Snapshot snapshot_;
  LogIndex commit_index_ = 0;//已经达成共识、确认提交的位置。
  LogIndex last_applied_ = 0;//已经实际执行到状态机的位置。
  std::map<NodeId, LogIndex> next_index_;//下一次Leader准备向该节点发送的日志索引。
  std::map<NodeId, LogIndex> match_index_;//已经确认该节点与 Leader 匹配的最高日志索引。
  std::set<NodeId> voters_old_;//旧的投票人集合，用于 Joint Consensus（联合共识）期间，确保在配置变更过程中，旧的投票人仍然参与投票。
  std::set<NodeId> voters_new_;//新的投票人集合，用于 Joint Consensus（联合共识）期间，确保在配置变更过程中，新的投票人也参与投票。
  std::set<NodeId> initial_voters_;//初始投票人集合，用于在节点启动时，确保在没有持久化状态的情况下，仍然能够进行选举和日志复制。

  uint64_t election_deadline_ms_ = 0;//选举超时时间，单位为毫秒，用于判断当前节点是否需要发起选举。
  uint64_t next_heartbeat_ms_ = 0;//下一次心跳发送时间，单位为毫秒，用于控制 Leader 节点向其他节点发送心跳的频率。
  uint64_t last_now_ms_ = 0;//上一次 Tick() 调用时的时间戳，单位为毫秒，用于计算选举超时和心跳发送的时间间隔。
  uint64_t rng_state_ = 0;//用于生成随机数的状态，用于在选举超时时间范围内生成随机的选举超时时间，以避免多个节点同时发起选举导致冲突。
};

}  // namespace raft
}  // namespace minikv
