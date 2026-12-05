#pragma once
// 这个头文件的作用等价于之前写的微型KV的"KVStore.h"
#include "minikv/options.h"
#include "minikv/slice.h"
#include "minikv/status.h"

#include <memory>
#include <string>

namespace minikv {

// DB缩写表示database，表示一个键值**数据库**。
//DB类是整个 MiniKV 单机存储引擎的对外接口（Interface）。外部程序通过这个类操作数据库
class DB {
 public:
  DB() = default; //可以类比为DB() {}。让编译器默认生成构造函数
  virtual ~DB() = default;//不同DB类的衍生类，内部实现不同，因此析构函数也要差异化，使用virtual。

  DB(const DB&) = delete; //禁止复制**构造** DB 对象。即：DB a(); DB b = a; 这种操作是非法的。A(const A&);：叫做复制构造函数
  //数据库管理对象通常不允许随意复制，两个数据库对象同时管理同一个文件、同一批线程或锁等资源。这样容易出现重复释放、资源竞争、状态不一致等问题。
  DB& operator=(const DB&) = delete;//明确禁止数据库对象之间的复制**赋值**。即：DB a(); DB b; b = a; 这种操作是非法的。等于说禁用了=运算符。
  //注意DB&返回的是DB的引用，不是指针！

  // 打开或创建数据库目录。成功时 *dbptr 接管所有权。
  // 以下是数据库的各种操作。对比自己实现的小型超迷你数据库，基本都是一样的
  static Status Open(const Options& options, const std::string& name,
                     DB** dbptr);//类内部共有的函数，无需强制要求通过具体实例调用

  //以下virtual，纯虚函数，表示DB类是一个抽象类，不能直接实例化。每个具体的数据库实现（如DiskDB, MemoryDB等）都需要继承DB类，并提供这些方法的具体实现。
  virtual Status Put(const WriteOptions& options, const Slice& key,
                     const Slice& value) = 0;
  virtual Status Delete(const WriteOptions& options, const Slice& key) = 0;
  virtual Status Get(const ReadOptions& options, const Slice& key,
                     std::string* value) = 0;

  // 刷盘并关闭相关文件；析构前应调用。
  virtual Status Close() = 0;
};

}  // namespace minikv
