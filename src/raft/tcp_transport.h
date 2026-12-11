#pragma once

#include "raft/transport.h"

#include <atomic>
#include <map>
#include <string>

namespace minikv {
namespace raft {

struct Endpoint {//节点的网络地址
  std::string host;
  uint16_t port = 0;
};

// Synchronous TCP transport. The endpoint map contains every node that may
// participate in the initial or a later joint-consensus configuration.
//这张表不仅包含初始集群的节点，还包含未来可能通过 Joint Consensus（联合共识） 加入集群的节点。
class TcpRaftTransport : public RaftTransport {
 public:
  explicit TcpRaftTransport(std::map<NodeId, Endpoint> endpoints);

  Status SendRequestVote(NodeId to, const rpc::RaftRequestVoteReq& req,
                         rpc::RaftRequestVoteResp* resp) override;
  Status SendAppendEntries(NodeId to, const rpc::RaftAppendEntriesReq& req,
                           rpc::RaftAppendEntriesResp* resp) override;
  Status SendInstallSnapshot(NodeId to,
                             const rpc::RaftInstallSnapshotReq& req,
                             rpc::RaftInstallSnapshotResp* resp) override;

 private:
  Status Call(NodeId to, rpc::MsgType request_type,
              rpc::MsgType response_type, const std::string& body,//已经编码好的body，包含 header 和 payload
              std::string* response_body);//三个公开通信函数共用的底层封装。

  std::map<NodeId, Endpoint> endpoints_;//节点 ID 到网络地址的映射表。通过 ID 找到节点的网络地址。
  std::atomic<uint64_t> next_request_id_{ 1 };//用于生成唯一的请求 ID，确保每个请求都有一个唯一的标识符。用于生成 message.h 中的 RPC Header的Request ID 的计数器。
  //可能有多个线程同时通过这个 Transport 发送 RPC。
};

}  // namespace raft
}  // namespace minikv
