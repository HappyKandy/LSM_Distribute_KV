#include "engine/write_batch.h"

#include "engine/coding.h"
#include "engine/memtable.h"

namespace minikv {
namespace {

void SetCount(std::string* rep, uint32_t n) { EncodeFixed32(&(*rep)[8], n); }//最后4字节是整批操作的数量(uint32_t)，所以从8开始写入

uint32_t GetCount(const std::string& rep) {
  return DecodeFixed32(rep.data() + 8);
}

}  // namespace

WriteBatch::WriteBatch() { Clear(); }

void WriteBatch::Clear() {
  rep_.clear();
  rep_.resize(kHeader);
  EncodeFixed64(&rep_[0], 0);
  EncodeFixed32(&rep_[8], 0);
}

void WriteBatch::SetSequence(SequenceNumber seq) {
  EncodeFixed64(&rep_[0], seq);
}

SequenceNumber WriteBatch::Sequence() const {
  return DecodeFixed64(rep_.data());//直接解码前64位，对应8字节序列号
}

size_t WriteBatch::Count() const { return GetCount(rep_); }

void WriteBatch::SetContents(const Slice& contents) {
  rep_.assign(contents.data(), contents.size());
}

void WriteBatch::Put(const Slice& key, const Slice& value) {
  SetCount(&rep_, GetCount(rep_) + 1);
  rep_.push_back(static_cast<char>(kTypeValue));
  PutLengthPrefixedSlice(&rep_, key);
  PutLengthPrefixedSlice(&rep_, value);//12字节batch头部+1字节操作类型+varint32的key长度+key数据+varint32的value长度+value数据
}

void WriteBatch::Delete(const Slice& key) {
  SetCount(&rep_, GetCount(rep_) + 1);//操作数量+1！之前有操作，那么这次就加1
  rep_.push_back(static_cast<char>(kTypeDeletion));
  PutLengthPrefixedSlice(&rep_, key);
}

Status WriteBatch::Iterate(Handler* handler) const {//负责解析每一条记录
  if (handler == nullptr) {
    return Status::InvalidArgument("null handler");
  }
  if (rep_.size() < kHeader) {
    return Status::Corruption("WriteBatch too small");
  }

  SequenceNumber seq = Sequence();
  Slice input(rep_.data() + kHeader, rep_.size() - kHeader);//Header 之后的全部操作记录
  uint32_t found = 0;
  const uint32_t count = GetCount(rep_);

  while (!input.empty()) {
    if (input.size() < 1) {
      return Status::Corruption("bad WriteBatch record");
    }
    const ValueType type = static_cast<ValueType>(input[0]);
    input.remove_prefix(1);

    Slice key;
    Slice value;
    if (!GetLengthPrefixedSlice(&input, &key)) {
      return Status::Corruption("bad WriteBatch key");
    }
    if (type == kTypeValue) {
      if (!GetLengthPrefixedSlice(&input, &value)) {
        return Status::Corruption("bad WriteBatch value");
      }
      handler->Put(key, value);
    } else if (type == kTypeDeletion) {
      handler->Delete(key);
    } else {
      return Status::Corruption("unknown WriteBatch tag");
    }
    ++seq;
    ++found;
    (void)seq;
  }

  if (found != count) {
    return Status::Corruption("WriteBatch count mismatch");
  }
  return Status::OK();
}

Status WriteBatch::InsertInto(MemTable* mem) const {//把 WriteBatch 中的所有操作真正应用到 MemTable。
  class MemTableInserter : public Handler {//Handler 把解析与执行分离，具体处理方式交给不同的 Handler 实现
   public:
    MemTableInserter(MemTable* m, SequenceNumber s) : mem_(m), seq_(s) {}

    void Put(const Slice& key, const Slice& value) override {
      mem_->Add(seq_, kTypeValue, key, value);
      ++seq_;
    }
    void Delete(const Slice& key) override {
      mem_->Add(seq_, kTypeDeletion, key, Slice());
      ++seq_;
    }

   private:
    MemTable* mem_;
    SequenceNumber seq_;
  };

  if (rep_.size() < kHeader) {
    return Status::Corruption("WriteBatch too small");
  }
  MemTableInserter inserter(mem, Sequence());
  return Iterate(&inserter);
}

}  // namespace minikv
