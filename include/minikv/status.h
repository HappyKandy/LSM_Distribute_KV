#pragma once

#include <string>

namespace minikv {

// 轻量状态码：成功或携带可读错误信息。
class Status {
 public:
  enum class Code : int {
    kOk = 0,
    kNotFound = 1,
    kCorruption = 2,
    kIOError = 3,
    kInvalidArgument = 4,
    kNotSupported = 5,
  };

  Status() = default;

  static Status OK() { return Status(); }//保证可读性，即Status s1; Status s2 = Status::OK();这两者效果是一样的
  static Status NotFound(const std::string& msg);
  static Status Corruption(const std::string& msg);
  static Status IOError(const std::string& msg);
  static Status InvalidArgument(const std::string& msg);
  static Status NotSupported(const std::string& msg);

  bool ok() const { return code_ == Code::kOk; }//后面的const:表示此函数是常量成员函数，不会对类中的成员变量进行修改
  bool IsNotFound() const { return code_ == Code::kNotFound; }
  bool IsCorruption() const { return code_ == Code::kCorruption; }
  bool IsIOError() const { return code_ == Code::kIOError; }
  bool IsInvalidArgument() const { return code_ == Code::kInvalidArgument; }

  Code code() const { return code_; }
  const std::string& message() const { return message_; }//直接返回成员字符串的引用，就不需要复制字符串内容了，避免副本拷贝的开销
  std::string ToString() const;

 private:
  Status(Code code, std::string message);//私有构造函数，外部无法直接调用，只能通过静态方法创建不同状态的对象

  Code code_ = Code::kOk;
  std::string message_;
};

}  // namespace minikv
