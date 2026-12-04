#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace minikv {
//Arena = 竞技场、场地。在计算机领域，它通常指 Arena Allocator（区域式内存分配器）。
// 块式分配器：MemTable / SkipList 节点只分配不单独释放，随 Arena 析构回收。
//不要每创建一个小对象，就单独申请和释放一次内存；而是提前申请一大块内存，然后从里面连续分配给许多小对象使用。集中分配，集中释放，减少内存碎片，提高性能。
class Arena {
 public:
  Arena();
  Arena(const Arena&) = delete;
  Arena& operator=(const Arena&) = delete;
  ~Arena();//Arena 的设计目标是在析构时集中释放它持有的内存块。让对象的生命周期负责管理资源的生命周期，RALL思想

  char* Allocate(size_t bytes);//申请指定字节数的内存。
  char* AllocateAligned(size_t bytes);//申请满足特定地址对齐要求的内存。bytes:一般都是sizeof(类型)，比如int是4字节，那么1000，1004，1008，这种就是对齐的

  size_t MemoryUsage() const {
	  return memory_usage_.load(std::memory_order_relaxed);//读取当前的内存使用量。指定本次原子读取采用宽松内存顺序。.load():读取原子变量的值。
	  //std::memory_order_relaxed表示不需要额外的同步操作，允许编译器和处理器对内存访问进行优化。
  }

 private:
	//Fallback 是“备用方案、回退方案”的意思
  char* AllocateFallback(size_t bytes);//当当前内存块剩余空间不足时，普通的快速分配路径无法完成分配，就需要进入备用分配流程。
  char* AllocateNewBlock(size_t block_bytes);

  char* alloc_ptr_ = nullptr;//表示当前分配位置。这里使用 char*，并不是因为 Arena 专门用于存放字符串！而是因为 char 的大小在 C++ 中恰好是一个字节（byte）。
  //因此，char * 非常适合进行字节级的地址操作。alloc_ptr += bytes; 就是将当前分配位置向前移动 bytes 个字节，为下一个分配做好准备。
  size_t alloc_bytes_remaining_ = 0;//当前块还有多少空间，当前内存块中还剩余多少字节可以分配
  std::vector<char*> blocks_;//存放字符指针的动态数组。保存每个分配的内存块的起始地址，方便在 Arena 析构时统一释放这些内存块。
  std::atomic<size_t> memory_usage_{0};
  //原子类型（Atomic Type），主要是为多线程编程提供安全的原子操作。
  //如果多个线程在没有同步的情况下读写同一个普通变量，并且至少一个线程写入，就可能产生 Data Race（数据竞争）
  //这里是记录已经使用的内存总量，有可能有多个线程同时分配内存，都要修改这个值，于是会产生竞争。
};

}  // namespace minikv
