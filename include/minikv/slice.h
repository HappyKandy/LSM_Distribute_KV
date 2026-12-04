#pragma once

#include <cassert>
#include <cstddef>
#include <cstring>
#include <string>

namespace minikv {

// 非拥有(non owning) 字符串视图，类似 string_view，避免无谓拷贝。创建 Slice 通常不需要复制原字符串的字符内容
// Slice 能灵活引用不同来源的字节数据。
class Slice {
 public:
  Slice() : data_(""), size_(0) {}
  Slice(const char* d, size_t n) : data_(d), size_(n) {}
  Slice(const std::string& s) : data_(s.data()), size_(s.size()) {}
  Slice(const char* s) : data_(s), size_(s == nullptr ? 0 : strlen(s)) {}

  const char* data() const { return data_; }
  size_t size() const { return size_; }
  bool empty() const { return size_ == 0; }

  char operator[](size_t i) const {
	  assert(i < size_);
      //assert 是断言，定义在：#include <cassert>它主要用于开发阶段检查程序员认为必定成立的条件。如果条件不成立，程序会终止并报告错误。
      //这里的断言是为了确保访问的索引 i 在有效范围内，即小于 size_。如果 i 超过了 size_，说明访问越界，程序会在调试阶段立即报错。
    return data_[i];
  }//相当于重载下标运算符[]，比如Slice s("hello"); char c = s[1]; // c = 'e'

  void clear() {
    data_ = "";
    size_ = 0;
  }

  void remove_prefix(size_t n) {
    assert(n <= size_);
    data_ += n;
    size_ -= n;
  }//移除 Slice 视图开头的 n 个字符。时间复杂度为 O(1)，因为它只是调整了指针和大小，而没有移动实际的字符数据。

  std::string ToString() const { return std::string(data_, size_); }

  int compare(const Slice& b) const;

  bool starts_with(const Slice& x) const {
    return (size_ >= x.size_) && (memcmp(data_, x.data_, x.size_) == 0);
  }
  //先检查长度是否足够，再比较前缀内容是否相同。memcmp 是一个标准库函数，用于比较两个内存块的内容。例如：memcmp("abcde", "abc", 3)返回 0，因为前 3 个字节完全相同。

 private:
  const char* data_;
  size_t size_;
};

inline bool operator==(const Slice& a, const Slice& b) {
  return a.compare(b) == 0;
}

inline bool operator!=(const Slice& a, const Slice& b) { return !(a == b); }

}  // namespace minikv

//风险：会出现悬空指针问题。Slice类只是一个非拥有的字符串视图，它并不管理所引用的字符数据的生命周期。
//如果原始数据被释放或超出作用域，Slice对象将引用无效的内存，从而导致悬空指针问题。因此，在使用Slice时，必须确保它引用的数据在Slice对象存在期间是有效的。
