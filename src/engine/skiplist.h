#pragma once

#include "engine/arena.h"
#include "minikv/slice.h"

#include <atomic>
#include <cassert>
#include <cstdlib>

namespace minikv {

// 有序跳表：O(log n) 插入与查找，节点分配在 Arena 上。
// 并发模型：单写多读需由上层加锁；本实现本身不做内部互斥。
template <typename Key, class Comparator>
class SkipList {
 private:
     //68-84行声明
	 struct Node;//前向声明，告诉编译器 SkipList 内部有一个 Node 结构体，后续会定义它的具体内容。这样可以在 SkipList 的成员函数中使用 Node* 类型的指针，而不需要立即知道 Node 的完整定义。

 public:
//explicit 关键字用于构造函数，防止隐式类型转换。它告诉编译器，这个构造函数只能通过显式调用来创建对象，而不能通过赋值或其他方式进行隐式转换。
  explicit SkipList(Comparator cmp, Arena* arena);

  SkipList(const SkipList&) = delete;
  SkipList& operator=(const SkipList&) = delete;

  void Insert(const Key& key);
  bool Contains(const Key& key) const;//判断是否存在某个键值

  //自制的迭代器
  class Iterator {
   public:
    explicit Iterator(const SkipList* list);

    bool Valid() const { return node_ != nullptr; }
    const Key& key() const {
      assert(Valid());
      return node_->key;
    }
    void Next();
    void Prev();
    void Seek(const Key& target);
    void SeekToFirst();
    void SeekToLast();

   private:
    const SkipList* list_;//指向当前要遍历的跳表。
    Node* node_;//指向当前迭代器所在的节点。
  };

 private:
  enum { kMaxHeight = 12 };//跳表最大高度为12层

  Node* NewNode(const Key& key, int height);
  int RandomHeight();
  bool Equal(const Key& a, const Key& b) const {
    return compare_(a, b) == 0;
  }
  bool KeyIsAfterNode(const Key& key, Node* n) const;
  Node* FindGreaterOrEqual(const Key& key, Node** prev) const;
  Node* FindLessThan(const Key& key) const;
  Node* FindLast() const;

  Comparator const compare_;
  Arena* const arena_;//指向外部Arena
  Node* const head_;//跳表的头节点
  std::atomic<int> max_height_;//当前实际使用的最大高度
  unsigned int rnd_;//随机高度生成器的内部状态
};

template <typename Key, class Comparator>
struct SkipList<Key, Comparator>::Node {
  explicit Node(const Key& k) : key(k) {}

  Key const key;

  //`release/acquire` 经常用于这种一个线程创建（发布）对象，另一个线程读取（获取）对象的场景。
  //就是信号量，实现线程间的同步
  Node* Next(int n) {
    assert(n >= 0);
    return next_[n].load(std::memory_order_acquire);
  }
  void SetNext(int n, Node* x) {
    assert(n >= 0);
    next_[n].store(x, std::memory_order_release);//store：写入，向原子变量存放一个新值。load：读取，从原子变量取出当前值。
  }

  // 柔性数组：实际高度在 NewNode 时分配。
  std::atomic<Node*> next_[1];
};
  
template <typename Key, class Comparator>
//在模板定义中，编译器遇到依赖模板参数的名字时，有时无法仅凭语法确定它究竟表示一个类型还是其他成员。（简称为套娃）
//因此需要使用 typename 关键字来明确告诉编译器，这个名字是一个类型。这里的 Node 是 SkipList<Key, Comparator> 的嵌套类型，依赖于模板参数 Key 和 Comparator，所以需要加上 typename。
typename SkipList<Key, Comparator>::Node* SkipList<Key, Comparator>::NewNode(
    const Key& key, int height) {
  char* mem = arena_->AllocateAligned(
      sizeof(Node) + sizeof(std::atomic<Node*>) * static_cast<size_t>(height - 1));
  return new (mem) Node(key);//有(mem):额外申请存储空间，直接在 mem 指向的已有内存中构造 Node 对象。
}

//终于开始声明构造函数了
template <typename Key, class Comparator>
inline SkipList<Key, Comparator>::SkipList(Comparator cmp, Arena* arena)
    : compare_(cmp),
      arena_(arena),
      head_(NewNode(Key(), kMaxHeight)),
      max_height_(1),
      rnd_(0xdeadbeefu) {//DEADBEEF 是程序员非常喜欢使用的十六进制常量之一,u表示无符号整数
  for (int i = 0; i < kMaxHeight; ++i) {
    head_->SetNext(i, nullptr);//将头节点所有层的 next 指针初始化为 nullptr
  }
}

//随机层数生成器
template <typename Key, class Comparator>
int SkipList<Key, Comparator>::RandomHeight() {
  static const unsigned int kBranching = 4;//每次有大约1/4的概率增加一层。几何分布
  int height = 1;
  while (height < kMaxHeight && (rnd_ = rnd_ * 214013u + 2531011u) % kBranching == 0) {
    ++height;//线性同余伪随机数生成器（LCG）。
  }//这里有个小巧思哈，就是这里不可能生成height>2的情况
  //rnd_除以4余3，模4结果依次为：2->1->0->3->2->1->0->3...
  //当余数为 0 后，下一次余数必定为 3！也就是说：它永远不可能连续两次满足增加高度的条件！
  //一种可能的改法：取较高位置的比特
  /*while (height < kMaxHeight) {
        rnd_ = rnd_ * 214013u + 2531011u;

        if (((rnd_ >> 16) % kBranching) != 0) {
            break;
        }

        ++height;
    }
*/
  assert(height > 0);
  assert(height <= kMaxHeight);
  return height;
}

template <typename Key, class Comparator>
bool SkipList<Key, Comparator>::KeyIsAfterNode(const Key& key, Node* n) const {
  return (n != nullptr) && (compare_(n->key, key) < 0);
}//判断目标 Key 是否排在节点 n 的后面。

//这个函数返回：第一个满足 node.key >= key的节点,没有满足条件的节点，就返回 nullptr。
template <typename Key, class Comparator>
typename SkipList<Key, Comparator>::Node*
SkipList<Key, Comparator>::FindGreaterOrEqual(const Key& key,
                                              Node** prev) const {
  //node**用来接收每一层中，目标插入位置之前的节点，视作node*的数组
  //这个prev数组就是空间换时间，记录好了，下次可以直接访问
  //找到了第一个大于等于key的节点，还顺便记录了每一层应该在哪里插入新节点。
  Node* x = head_;
  int level = max_height_.load(std::memory_order_relaxed) - 1;//从最顶层往下面查找 
  while (true) {
    Node* next = x->Next(level);
    if (KeyIsAfterNode(key, next)) {
      x = next;
    } else {
      if (prev != nullptr) {
        prev[level] = x;//每一层能到达的极限位置
      }
      if (level == 0) {
        return next;
      }
      --level;
    }
  }
}

template <typename Key, class Comparator>
typename SkipList<Key, Comparator>::Node*
SkipList<Key, Comparator>::FindLessThan(const Key& key) const {
  Node* x = head_;
  int level = max_height_.load(std::memory_order_relaxed) - 1;
  while (true) {
    assert(x == head_ || compare_(x->key, key) < 0);
    Node* next = x->Next(level);
    if (next == nullptr || compare_(next->key, key) >= 0) {
      if (level == 0) {
        return x;
      }
      --level;
    } else {
      x = next;
    }
  }
}

//返回跳表中最后一个节点（最大键值的节点），如果跳表为空，则返回头节点。
template <typename Key, class Comparator>
typename SkipList<Key, Comparator>::Node* SkipList<Key, Comparator>::FindLast()
    const {
  Node* x = head_;
  int level = max_height_.load(std::memory_order_relaxed) - 1;
  while (true) {
    Node* next = x->Next(level);
    if (next == nullptr) {
      if (level == 0) {
        return x;
      }
      --level;
    } else {
      x = next;
    }
  }
}

//跳表的插入操作：先找到每一层的插入位置，然后创建新节点并更新指针。
template <typename Key, class Comparator>
void SkipList<Key, Comparator>::Insert(const Key& key) {
  Node* prev[kMaxHeight];
  Node* x = FindGreaterOrEqual(key, prev);//通过查找函数，记录每一层插入位置的前驱节点
  assert(x == nullptr || !Equal(key, x->key));//如果已经存在相同的 Key，就认为插入违反了程序设计约定

  const int height = RandomHeight();//为新节点生成随机高度
  //如果随机高度超过当前最大高度：
  if (height > max_height_.load(std::memory_order_relaxed)) {
    for (int i = max_height_.load(std::memory_order_relaxed); i < height; ++i) {
      prev[i] = head_;
    }//需要把新增层级的前驱设成头节点,因为之前根本不存在这么高的索引层。
    max_height_.store(height, std::memory_order_relaxed);
  }

  x = NewNode(key, height);//终于开始创建新节点了
  for (int i = 0; i < height; ++i) {
    x->SetNext(i, prev[i]->Next(i));
    prev[i]->SetNext(i, x);//就是非常熟悉的链表插入节点操作
  }
}

template <typename Key, class Comparator>
bool SkipList<Key, Comparator>::Contains(const Key& key) const {
  Node* x = FindGreaterOrEqual(key, nullptr);
  return x != nullptr && Equal(key, x->key);
}

template <typename Key, class Comparator>
inline SkipList<Key, Comparator>::Iterator::Iterator(const SkipList* list)
    : list_(list), node_(nullptr) {}

template <typename Key, class Comparator>
void SkipList<Key, Comparator>::Iterator::Next() {
  assert(Valid());
  node_ = node_->Next(0);
}//因为所有节点都存在于最底层 Level 0。

template <typename Key, class Comparator>
void SkipList<Key, Comparator>::Iterator::Prev() {
  assert(Valid());
  node_ = list_->FindLessThan(node_->key);
  if (node_ == list_->head_) {
    node_ = nullptr;
  }
}

//相当于lower_bound()，返回第一个大于等于目标键的节点，如果没有找到，就返回nullptr。
template <typename Key, class Comparator>
void SkipList<Key, Comparator>::Iterator::Seek(const Key& target) {
  node_ = list_->FindGreaterOrEqual(target, nullptr);
}

template <typename Key, class Comparator>
void SkipList<Key, Comparator>::Iterator::SeekToFirst() {
  node_ = list_->head_->Next(0);
}

template <typename Key, class Comparator>
void SkipList<Key, Comparator>::Iterator::SeekToLast() {
  node_ = list_->FindLast();
  if (node_ == list_->head_) {
    node_ = nullptr;
  }
}

}  // namespace minikv
