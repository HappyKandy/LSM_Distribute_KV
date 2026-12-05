#include "engine/compaction.h"

#include "engine/dbformat.h"
#include "engine/filename.h"

#include <algorithm>
#include <functional>
#include <map>
#include <queue>

namespace minikv {

int SizeTierBucket(uint64_t file_size) {
  if (file_size < 1024) {
    return 0;
  }
  int tier = 0;
  uint64_t x = file_size;
  while (x >= 2048) {
    x >>= 1;
    ++tier;
  }
  return tier;
}

bool PickSizeTieredCompaction(const std::vector<std::unique_ptr<Table>>& tables,//当前所有 SSTable
                              size_t trigger,//触发阈值，桶内文件数达到该阈值则触发合并
	std::vector<size_t>* inputs) {//返回值：是否需要进行 Compaction；inputs：需要进行 Compaction 的 SSTable 索引集合。
  inputs->clear();
  if (tables.size() < trigger) {
    return false;
  }

  std::map<int, std::vector<size_t>> buckets;
  for (size_t i = 0; i < tables.size(); ++i) {
    buckets[SizeTierBucket(tables[i]->file_size())].push_back(i);
  }

  for (auto& kv : buckets) {
    auto& idxs = kv.second;
    if (idxs.size() < trigger) {
      continue;
    }
    std::sort(idxs.begin(), idxs.end(), [&](size_t a, size_t b) {
      return tables[a]->number() < tables[b]->number();
    });
    inputs->assign(idxs.begin(),
                   idxs.begin() + static_cast<std::ptrdiff_t>(trigger));
    return true;
  }
  return false;
}

namespace {

struct HeapItem {
  Table::Iterator* it = nullptr;
  bool operator>(const HeapItem& o) const {
	  return CompareInternalKey(it->key(), o.it->key()) > 0;//比较两个 Internal Key 的大小，返回 true 表示当前 Internal Key 大于另一个 Internal Key
  }
};

}  // namespace

//多路归并排序：将若干 SSTable 归并为一张新表：同 user_key 只保留最新版本。
Status CompactTables(Env* env, const std::string& output_fname,//env:文件系统接口
                     const std::vector<Table*>& inputs) {
  std::vector<std::unique_ptr<Table::Iterator>> owned;
  std::priority_queue<HeapItem, std::vector<HeapItem>, std::greater<HeapItem>>
      heap;//每次 heap.top() 都能取出当前最小的 Internal Key，小根堆

  for (Table* t : inputs) {
    auto it = std::unique_ptr<Table::Iterator>(t->NewIterator());//遍历所有输入 SSTable。为每张表创建一个迭代器，并定位到第一条记录。
    it->SeekToFirst();
    if (!it->status().ok()) {
      return it->status();
    }
    if (it->Valid()) {
      Table::Iterator* raw = it.get();//取得迭代器的原始指针。
      owned.push_back(std::move(it));//将 unique_ptr 的所有权转移给 owned。
      heap.push(HeapItem{raw});//把原始指针放进堆中
    }
  }

  TableBuilder builder(env, output_fname);
  std::string last_user_key;
  bool has_last = false;

  while (!heap.empty()) {
    HeapItem top = heap.top();
    heap.pop();
    if (!top.it->status().ok()) {
      builder.Abandon().ok();
      return top.it->status();
    }

    const Slice ikey = top.it->key();
    const Slice ukey = ExtractUserKey(ikey);
    const bool drop =
        has_last && ukey.compare(Slice(last_user_key)) == 0;//如果当前 UserKey 和上一次输出的 UserKey 一样，就说明这是同一个 Key 的另一个版本，丢弃！
    if (!drop) {//只有第一次出现的 UserKey 才写入新 SSTable
      builder.Add(ikey, top.it->value());
      last_user_key.assign(ukey.data(), ukey.size());
      has_last = true;
    }

    top.it->Next();
    if (!top.it->status().ok()) {
      builder.Abandon().ok();
      return top.it->status();
    }
    if (top.it->Valid()) {
      heap.push(top);
    }
  }

  if (builder.NumEntries() == 0) {
    return builder.Abandon();
  }
  return builder.Finish();
}

}  // namespace minikv
