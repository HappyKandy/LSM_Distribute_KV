#include "engine/arena.h"

#include <cassert>
#include <cstdlib>

namespace minikv {
namespace {

constexpr size_t kBlockSize = 4096;//constexpr, 这是 C++11 引入的关键字，表示在满足规则时可用于编译期常量表达式。

}  // namespace,放进匿名命名空间, 因为这个常量仅供当前.cpp 文件使用，不需要暴露到其他文件。

Arena::Arena() = default;//构造 Arena 时还没有申请那块 4096 字节的内存！
//它采用的是按需分配（Lazy Allocation）：第一次调用 Allocate() 时，才会根据需要申请内存。

Arena::~Arena() {
  for (char* block : blocks_) {
    delete[] block; //new[] 和 delete[] 应当配对使用
  }
}//析构函数中，遍历 blocks_ 向量，释放每个分配的内存块。
//由于 Arena 的设计目标是集中管理内存，因此在 Arena 对象销毁时，会统一释放它持有的所有内存块，避免了内存泄漏。

char* Arena::AllocateFallback(size_t bytes) {
  if (bytes > kBlockSize / 4) { // 这里是LevelDB的经验阈值，官方注释原话大意是：对象超过 block 的四分之一就单独分配，避免在 leftover 里浪费太多空间。
    char* result = AllocateNewBlock(bytes);
    return result;
  }//它不会修改 alloc_ptr_ 和 alloc_bytes_remaining_，因为希望比较大的对象使用独立内存块，而不占用当前用于小对象的标准分配块。
  alloc_ptr_ = AllocateNewBlock(kBlockSize);
  alloc_bytes_remaining_ = kBlockSize;
  char* result = alloc_ptr_;
  alloc_ptr_ += bytes;
  alloc_bytes_remaining_ -= bytes;
  return result;
}

char* Arena::AllocateNewBlock(size_t block_bytes) {
  char* result = new char[block_bytes];//new char[] 申请的是原始字符数组
  blocks_.push_back(result);
  memory_usage_.fetch_add(block_bytes + sizeof(char*), //加一个指针大小？因为每申请一个内存块，blocks_ 还需要保存一个指针来管理它。
                          std::memory_order_relaxed);//把原子变量增加 x，并返回增加之前的旧值
  return result;
}

char* Arena::Allocate(size_t bytes) {
  assert(bytes > 0);
  if (bytes <= alloc_bytes_remaining_) {
    char* result = alloc_ptr_;
    alloc_ptr_ += bytes;
    alloc_bytes_remaining_ -= bytes;//分配操作只是加减法，可以减少分配开销
    return result;
  }
  
  return AllocateFallback(bytes);//如果当前内存块剩余空间不足，就调用 AllocateFallback() 进入备用分配流程。
}

//分配指定大小的内存，并且保证返回的地址满足规定的字节对齐要求
char* Arena::AllocateAligned(size_t bytes) {
  constexpr size_t align = (sizeof(void*) > 8) ? sizeof(void*) : 8;//常见64位系统上，这个指针的大小是8.
  //x&(x - 1) = 0 , 当且仅当 x 是 2 的整数次幂。
  static_assert((align & (align - 1)) == 0, "align must be power of two");//编译时检查，条件不满足就编译失败。

  const size_t current_mod =
      reinterpret_cast<uintptr_t>(alloc_ptr_) & (align - 1);//reinterpret_cast 更偏向底层操作，经常用于指针和整数之间的转换。
  //uintptr_t 是无符号整数类型，足够大以容纳指针。它的大小通常与平台的地址空间大小一致。把指针转换成适合保存地址数值的无符号整数类型
  //& (align - 1) 是一种快速计算取模的方法，适用于 align 是 2 的幂的情况。
  const size_t slop = (current_mod == 0) ? 0 : (align - current_mod);//slop:表示当前分配位置到下一个对齐位置的字节数。current_mod == 0 表示当前地址已经对齐，无需额外调整。
  const size_t needed = bytes + slop;
  char* result = nullptr;
  if (needed <= alloc_bytes_remaining_) {
    result = alloc_ptr_ + slop;
    alloc_ptr_ += needed;
    alloc_bytes_remaining_ -= needed;
  } else {
    result = AllocateFallback(bytes);
  }//和之前的 Allocate() 方法类似，只不过需要加上slop变成needed。先尝试在当前内存块中分配，如果剩余空间不足，就调用 AllocateFallback() 进入备用分配流程。
  assert((reinterpret_cast<uintptr_t>(result) & (align - 1)) == 0);
  return result;//返回分配的内存地址，保证满足对齐要求。
}

}  // namespace minikv
