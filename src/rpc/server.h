#pragma once

#include "minikv/status.h"
#include "rpc/message.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace minikv {
namespace rpc {

// 请求/响应处理：输入为完整 payload（含 header），输出完整 payload。
using RpcHandler =
    std::function<Status(const std::string& req_payload, std::string* resp_payload)>;

class RpcServer {
 public:
  RpcServer();
  ~RpcServer();

  RpcServer(const RpcServer&) = delete;
  RpcServer& operator=(const RpcServer&) = delete;

  void SetHandler(RpcHandler handler);//注册业务处理函数

  // host 例如 "127.0.0.1"；port=0 表示由内核分配临时端口。
  Status Start(const std::string& host, uint16_t port);//启动服务器，监听指定地址和端口
  void Stop();

  uint16_t BoundPort() const { return bound_port_; }//获取实际绑定的端口
  bool Running() const { return running_.load(); }//判断服务器是否处于运行状态

 private:
  void AcceptLoop();//用于接收客户端连接请求的循环函数
  void ServeClient(int client_fd);//各客户端可以由不同线程并发处理

  RpcHandler handler_;
  std::atomic<bool> running_{false};
  int listen_fd_ = -1;//监听 Socket,负责接收新的连接请求。
  // 服务端有两种Socket类型：监听Socket和已连接Socket。监听Socket用于接收新的连接请求，而已连接Socket用于与已连接的客户端进行通信。
  uint16_t bound_port_ = 0;//实际绑定的端口号
  std::thread accept_thread_;//用于处理客户端连接请求的线程
  std::mutex mu_;//用于保护对客户端套接字集合的访问
  std::set<int> client_fds_;//用于存储已连接客户端的套接字文件描述符
  std::vector<std::thread> client_threads_;//用于处理客户端请求的线程
};

}  // namespace rpc
}  // namespace minikv
