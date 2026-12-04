#include "minikv/status.h"

namespace minikv {

Status::Status(Code code, std::string message)
	: code_(code), message_(std::move(message)) {
}//使用std::move(message)是为了避免不必要的字符串拷贝，提高性能。因为message是一个右值引用，表示可以被移动，而不是复制。
//为已有的私有构造函数**提供实现**，而不是在类外部调用。并没有违反任何访问权限规则

Status Status::NotFound(const std::string& msg) {
  return Status(Code::kNotFound, msg);
}
//为什么这里可以直接访问类的private构造函数？因为这里的NotFound是Status类的静态成员函数，静态成员函数可以访问类的私有成员，包括私有构造函数。
//静态成员函数属于类本身，而不是类的某个实例，因此它们可以直接调用私有构造函数来创建Status对象。

Status Status::Corruption(const std::string& msg) {
  return Status(Code::kCorruption, msg);
}

Status Status::IOError(const std::string& msg) {
  return Status(Code::kIOError, msg);
}

Status Status::InvalidArgument(const std::string& msg) {
  return Status(Code::kInvalidArgument, msg);
}

Status Status::NotSupported(const std::string& msg) {
  return Status(Code::kNotSupported, msg);
}

std::string Status::ToString() const {
  switch (code_) {
    case Code::kOk:
      return "OK";
    case Code::kNotFound:
      return "NotFound: " + message_;
    case Code::kCorruption:
      return "Corruption: " + message_;
    case Code::kIOError:
      return "IO error: " + message_;
    case Code::kInvalidArgument:
      return "Invalid argument: " + message_;
    case Code::kNotSupported:
      return "Not supported: " + message_;
  }
  return "Unknown status";
}

}  // namespace minikv
