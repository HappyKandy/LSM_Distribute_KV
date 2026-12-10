#include "rpc/client.h"

#include "rpc/codec.h"
#include "engine/coding.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <vector>

namespace minikv {
namespace rpc {
namespace {

Status IoWriteAll(int fd, const char* data/*待发送数据的起始地址*/, size_t n/*总共需要发送多少字节*/) {
  size_t off = 0;/*当前已经发送的字节数*/
  while (off < n) {
    const ssize_t w = ::send(fd, data + off, n - off, MSG_NOSIGNAL/*避免 Socket 写入时因为对端关闭连接而触发 SIGPIPE 信号，导致进程意外终止。*/);
    if (w < 0) {
      if (errno == EINTR) {//EINTR 表示系统调用被信号中断。
        continue;
      }
      return Status::IOError(std::string("send: ") + std::strerror(errno));
    }
    if (w == 0) {
      return Status::IOError("send returned 0");
    }
	off += static_cast<size_t>(w);//send 返回此次实际发送的字节数，累加到 off 中，直到 off == n，表示所有数据都发送完毕。
  }
  return Status::OK();
}

Status IoReadExact(int fd, char* data, size_t n) {
  size_t off = 0;
  while (off < n) {
    const ssize_t r = ::recv(fd, data + off, n - off, 0);
	if (r < 0) {//r < 0表示读取失败，可能是因为网络错误、对端关闭连接等原因。
      if (errno == EINTR) {
        continue;
      }
      return Status::IOError(std::string("recv: ") + std::strerror(errno));
    }
    if (r == 0) {//r = 0代表对端关闭连接
      return Status::IOError("peer closed");
    }
    off += static_cast<size_t>(r);
  }
  return Status::OK();
}

}  // namespace

Status WriteFrame(int fd, const std::string& payload) {
  std::string frame;
  Status s = EncodeFrame(payload, &frame);
  if (!s.ok()) {
    return s;
  }
  return IoWriteAll(fd, frame.data(), frame.size());
}

Status ReadFrame(int fd, std::string* payload) {
  char lenbuf[4];
  Status s = IoReadExact(fd, lenbuf, 4);//先读取 4 字节的长度前缀
  if (!s.ok()) {
    return s;
  }
  const uint32_t len = DecodeFixed32(lenbuf);
  if (len > kRpcMaxPayload) {
    return Status::Corruption("frame length too large");
  }
  payload->assign(static_cast<size_t>(len), '\0');
  if (len == 0) {
    return Status::OK();
  }
  return IoReadExact(fd, &(*payload)[0], len);//读取指定长度的 Payload 数据
}

RpcClient::RpcClient() = default;

RpcClient::~RpcClient() { Close(); }

void RpcClient::Close() {
  if (fd_ >= 0) {
    ::close(fd_);
    fd_ = -1;
  }
}

Status RpcClient::Connect(const std::string& host, uint16_t port) {//建立 TCP 连接
  Close();//首先关闭之前的连接，然后创建新的 Socket。
  const int fd = ::socket(AF_INET/*IPv4*/, SOCK_STREAM/*使用面向字节流的 Socket,TCP*/, 0);
  if (fd < 0) {
    return Status::IOError(std::string("socket: ") + std::strerror(errno));
  }
  timeval timeout{};
  timeout.tv_sec = 3;//设置接收和发送超时时间为 3 秒
  ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO/*设置接收超时*/, &timeout, sizeof(timeout));
  ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO/*设置发送超时*/, &timeout, sizeof(timeout));

  sockaddr_in addr {};//IPv4 地址结构体。
  addr.sin_family = AF_INET;//指定地址族为 IPv4
  addr.sin_port = htons(port);//将主机字节序的端口号转换为网络字节序（大端序），并赋值给 sin_port。
  //Host TO Network Short。作用是将主机字节序转换成网络字节序。网络协议规定多字节整数采用大端序。
  if (::inet_pton(AF_INET, host.c_str(), &addr.sin_addr)/*负责将 IPv4 点分十进制字符串转换成二进制地址。*/ != 1) {
    ::close(fd);
    return Status::InvalidArgument("bad host address");
  }
  if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
    const std::string err = std::strerror(errno);
    ::close(fd);
    return Status::IOError("connect: " + err);
  }
  fd_ = fd;//将新创建的 Socket 的文件描述符保存到 fd_ 成员变量中，以便后续的读写操作使用。
  return Status::OK();
}

Status RpcClient::Call(const std::string& req_payload, std::string* resp_payload) {
  if (fd_ < 0) {
    return Status::IOError("client not connected");
  }
  if (resp_payload == nullptr) {
    return Status::InvalidArgument("null resp");
  }
  Status s = WriteFrame(fd_, req_payload);
  if (!s.ok()) {
    return s;
  }
  return ReadFrame(fd_, resp_payload);
}

Status RpcClient::CallPing(const std::string& nonce, std::string* echoed,
                           uint64_t request_id) {
  Ping req;
  req.nonce = nonce;
  std::string body;
  Status s = EncodePing(req, &body);
  if (!s.ok()) {
    return s;
  }
  RpcHeader header;
  header.type = MsgType::kPing;
  header.request_id = request_id;
  std::string payload;
  s = EncodePayload(header, body, &payload);//将 Ping 请求编码为 Payload，包含 RpcHeader 和请求体。
  if (!s.ok()) {
    return s;
  }

  std::string resp_payload;
  s = Call(payload, &resp_payload);
  if (!s.ok()) {
    return s;
  }
  //开始解码相应的 Payload，提取 RpcHeader 和 Pong 响应体。
  RpcHeader rh;
  std::string rbody;
  s = DecodePayload(resp_payload, &rh, &rbody);
  if (!s.ok()) {
    return s;
  }
  if (rh.type != MsgType::kPong) {
    return Status::Corruption("expected Pong");
  }
  if (rh.request_id != request_id) {
    return Status::Corruption("request_id mismatch");
  }
  Pong pong;
  s = DecodePong(rbody, &pong);
  if (!s.ok()) {
    return s;
  }
  if (echoed != nullptr) {
    *echoed = pong.nonce;
  }
  return Status::OK();
}

}  // namespace rpc
}  // namespace minikv
