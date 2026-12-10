#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace minikv {
namespace rpc {

// 帧： [len:u32 LE][payload]
// payload： [magic:u32][version:u16][type:u16][request_id:u64][body...]
constexpr uint32_t kRpcMagic = 0x314b564d;  // 'MVK1' LE;协议魔数,小端序存储后，对应 ASCII 字符串 MVK1。
constexpr uint16_t kRpcVersion = 1;
constexpr size_t kRpcHeaderSize = 4 + 2 + 2 + 8;  // 16
constexpr size_t kRpcMaxPayload = 16 * 1024 * 1024;//16MB，RPC payload 最大值限制。

enum class MsgType : uint16_t {
  //网络连通性测试
  kPing = 1,//心跳检测，测试节点间通信是否正常
  kPong = 2,//心跳响应，确认节点间通信正常

  // KV操作
  kKvPutReq = 10,
  kKvPutResp = 11,
  kKvGetReq = 12,
  kKvGetResp = 13,
  kKvDeleteReq = 14,
  kKvDeleteResp = 15,

  // Raft共识通信,选举、日志复制、快照安装
  kRaftRequestVoteReq = 20,
  kRaftRequestVoteResp = 21,
  kRaftAppendEntriesReq = 22,
  kRaftAppendEntriesResp = 23,
  kRaftInstallSnapshotReq = 24,
  kRaftInstallSnapshotResp = 25,
};

struct RpcHeader {
  uint32_t magic = kRpcMagic;
  uint16_t version = kRpcVersion;
  MsgType type = MsgType::kPing;
  uint64_t request_id = 0;
};

struct Ping {
  std::string nonce;//心跳检测请求中携带的随机数，用于验证响应的正确性
};

struct Pong {
  std::string nonce;
};
//Resp表示响应
struct KvPutReq {
  std::string key;
  std::string value;
};

struct KvPutResp {
  int32_t code = 0;  // 0=OK
  std::string message;
};

struct KvGetReq {
  std::string key;
};

struct KvGetResp {
  int32_t code = 0;  // 0=OK, 1=NotFound
  std::string value;
  std::string message;//错误信息
};

struct KvDeleteReq {
  std::string key;
};

struct KvDeleteResp {
  int32_t code = 0;//0=OK, 1=NotFound
  std::string message;
};

//选举请求
struct RaftRequestVoteReq {
  uint64_t term = 0;//请求投票的任期
  uint64_t candidate_id = 0;//候选人 ID
  uint64_t last_log_index = 0;//候选人最后一条日志的索引
  uint64_t last_log_term = 0;//候选人最后一条日志的任期
  //投票节点不能投票给日志比自己更旧的候选者。
};

struct RaftRequestVoteResp {
  uint64_t term = 0;//响应的任期
  uint8_t vote_granted = 0;//是否授予投票
};

struct RaftLogEntry {
  uint64_t term = 0;//日志条目的任期
  std::string command;//日志条目包含的命令
};
//日志复制请求
struct RaftAppendEntriesReq {
  uint64_t term = 0;//Leader的任期
  uint64_t leader_id = 0;//Leader的节点ID
  uint64_t prev_log_index = 0;//前一条日志的索引
  uint64_t prev_log_term = 0;//前一条日志的任期
  uint64_t leader_commit = 0;//Leader已提交的日志索引
  std::vector<RaftLogEntry> entries;//日志条目列表，包含了需要复制到其他节点的日志条目
};

struct RaftAppendEntriesResp {
  uint64_t term = 0;//响应的任期
  uint8_t success = 0;//是否成功追加日志条目
};

struct RaftInstallSnapshotReq {
  uint64_t term = 0;//响应的任期
  uint64_t leader_id = 0;//Leader的节点ID
  uint64_t last_included_index = 0;//最后包含的日志索引
  uint64_t last_included_term = 0;//最后包含的日志任期
  std::string data;//快照数据
};

struct RaftInstallSnapshotResp {
  uint64_t term = 0;//响应的任期
  uint8_t success = 0;//是否成功安装快照
};

}  // namespace rpc
}  // namespace minikv
