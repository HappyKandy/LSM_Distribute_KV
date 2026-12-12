#pragma once

#include "cluster/shard_cluster.h"
#include "minikv/status.h"
#include "raft/node.h"

#include <atomic>
#include <cstdint>
#include <string>

namespace minikv {
namespace cluster {

// Adapts the cluster API to the KV messages defined by the RPC protocol.
//将集群 API 适配到 RPC 协议定义的 KV 消息。

class KvRpcService {/*集群级服务端*/
 public:
  explicit KvRpcService(ShardCluster* cluster) : cluster_(cluster) {}
  Status Handle(const std::string& request_payload,
                std::string* response_payload);

 private:
	 ShardCluster* cluster_;//集群对象
};

// RPC facade for one independently deployed Raft replica and its local DB.
// 为一个独立部署的 Raft 副本及其本地数据库提供 RPC 统一接口。
// The same listener accepts both Raft peer traffic and client KV traffic.
//同一个网络监听器同时接收 Raft 节点间的通信请求，以及外部客户端的 KV 操作请求。
//同一个监听 Socket，同时接收 Raft 内部通信和外部 KV 请求

class RaftKvRpcService {/*单个 Raft 副本的服务端，同时处理 KV 请求和 Raft 请求*/
 public:
  RaftKvRpcService(raft::RaftNode* node, DB* db) : node_(node), db_(db) {}
  Status Handle(const std::string& request_payload,
                std::string* response_payload);

 private:
  raft::RaftNode* node_;//Raft 节点对象
  DB* db_;//本地数据库对象
};

// Network client for Put/Get/Delete. Routing remains server-side so topology
// changes do not require rebuilding the client.
//用于执行 Put/Get/Delete 操作的网络客户端。路由逻辑保留在服务端，因此集群拓扑发生变化时，无须重新构建客户端。
class RemoteClusterClient {
 public:
  RemoteClusterClient(std::string host, uint16_t port);

  Status Put(const std::string& key, const std::string& value);
  Status Get(const std::string& key, std::string* value);
  Status Delete(const std::string& key);

 private:
  Status Call(rpc::MsgType request_type, rpc::MsgType response_type,
              const std::string& request_body, std::string* response_body);

  std::string host_;
  uint16_t port_;
  std::atomic<uint64_t> next_request_id_{1};
};

}  // namespace cluster
}  // namespace minikv
