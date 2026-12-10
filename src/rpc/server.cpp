#include "rpc/server.h"

#include "rpc/client.h"
#include "rpc/codec.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <vector>

namespace minikv {
namespace rpc {

RpcServer::RpcServer() = default;

RpcServer::~RpcServer() { Stop(); }

void RpcServer::SetHandler(RpcHandler handler) { handler_ = std::move(handler); }

Status RpcServer::Start(const std::string& host, uint16_t port) {
	if (running_.load()) {//判断服务器是否已经在运行
    return Status::InvalidArgument("server already running");
  }
	if (!handler_) {//判断是否已经注册了业务处理函数
    return Status::InvalidArgument("handler not set");
  }

  const int fd = ::socket(AF_INET, SOCK_STREAM, 0);//创建一个 TCP 套接字
  if (fd < 0) {
    return Status::IOError(std::string("socket: ") + std::strerror(errno));
  }

  int yes = 1;
  ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));//设置套接字选项，允许地址重用，以便在服务器重启时能够快速绑定到相同的地址和端口。

  //标准流程：bind, listen, accept, read/write, close
  sockaddr_in addr {};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  if (::inet_pton(AF_INET, host.c_str(), &addr.sin_addr) != 1) {
    ::close(fd);
    return Status::InvalidArgument("bad host address");
  }
  if (::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
    const std::string err = std::strerror(errno);
    ::close(fd);
    return Status::IOError("bind: " + err);
  }
  if (::listen(fd, 64) < 0) {
    const std::string err = std::strerror(errno);
    ::close(fd);
    return Status::IOError("listen: " + err);
  }

  sockaddr_in bound{};//获取实际绑定的端口号
  socklen_t blen = sizeof(bound);//获取套接字地址结构的长度
  if (::getsockname(fd, reinterpret_cast<sockaddr*>(&bound), &blen) == 0) {
	  bound_port_ = ntohs(bound.sin_port);//将网络字节序的端口号转换为主机字节序，并存储在 bound_port_ 中
  } else {
	  bound_port_ = port;//如果获取实际绑定的端口号失败，则使用传入的 port 作为实际绑定的端口号
  }

  listen_fd_ = fd;
  running_.store(true);
  accept_thread_ = std::thread(&RpcServer::AcceptLoop, this);//启动一个新的线程，执行 AcceptLoop 函数，用于接收客户端连接请求
  return Status::OK();
}

void RpcServer::Stop() {
  if (!running_.exchange(false)/*exchange:将当前值修改为 false。返回修改之前的旧值。*/) {
    if (listen_fd_ >= 0) {
      ::close(listen_fd_);
      listen_fd_ = -1;
    }
    return;
  }
  if (listen_fd_ >= 0) {
    ::shutdown(listen_fd_, SHUT_RDWR/*关闭双向通信*/);
    ::close(listen_fd_);
    listen_fd_ = -1;
  }
  if (accept_thread_.joinable()/**/) {
	  accept_thread_.join()/*join() 会阻塞当前调用线程，直到目标线程执行结束。*/;//等待 AcceptLoop 线程结束
  }
  //这里先等待监听线程退出，确保不会再创建新的客户端处理线程。然后关闭所有客户端连接的双向通信：
  {
    std::lock_guard<std::mutex> lock(mu_);//使用互斥锁保护对客户端套接字集合的访问，确保线程安全
    for (int fd : client_fds_) ::shutdown(fd, SHUT_RDWR);
  }//花括号表示锁的作用域，互斥锁会在此处自动释放。
  for (auto& worker : client_threads_) {
	  if (worker.joinable()) worker.join();//等待所有客户端处理线程结束
  }
  client_threads_.clear();
}

void RpcServer::AcceptLoop() {
  while (running_.load()) {
    sockaddr_in peer {};
    socklen_t plen = sizeof(peer);
    const int cfd =/*child socket file descriptor*/
        ::accept(listen_fd_, reinterpret_cast<sockaddr*>(&peer), &plen);
    if (cfd < 0) {
      if (!running_.load()) {
        break;
      }
      if (errno == EINTR || errno == EAGAIN) {
        continue;
      }
      // listen_fd 被关闭时也会失败，退出循环。
      break;
    }
	std::lock_guard<std::mutex> lock(mu_);//使用互斥锁保护对客户端套接字集合的访问，确保线程安全
    if (!running_.load()) {
      ::close(cfd);
      break;
    }
	client_fds_.insert(cfd);//将新连接的客户端套接字文件描述符添加到 client_fds_ 集合中，以便后续管理和关闭。
	client_threads_.emplace_back(&RpcServer::ServeClient, this, cfd);//为每个客户端连接创建一个新的线程，执行 ServeClient 函数，用于处理客户端请求
  }
}

void RpcServer::ServeClient(int client_fd) {//处理客户端请求的函数
  while (running_.load()) {
    std::string req;
    Status s = ReadFrame(client_fd, &req);
    if (!s.ok()) {
      break;
    }
    std::string resp;
    if (handler_) {
      s = handler_(req, &resp);
    } else {
      s = Status::IOError("no handler");
    }
    if (!s.ok()) {
      // Protocol errors terminate the current connection.
      break;
    }
    s = WriteFrame(client_fd, resp);
    if (!s.ok()) {
      break;
    }
  }
  {
    std::lock_guard<std::mutex> lock(mu_);//使用互斥锁保护对客户端套接字集合的访问，确保线程安全
    client_fds_.erase(client_fd);
  }
  ::close(client_fd);
}

}  // namespace rpc
}  // namespace minikv
