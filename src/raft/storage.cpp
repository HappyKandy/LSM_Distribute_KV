#include "raft/storage.h"

#include "engine/coding.h"
#include "engine/crc32c.h"
#include "env.h"
#include "minikv/slice.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <memory>

namespace minikv {
namespace raft {
namespace {


//可靠持久化：CRC32C 检查数据完整性，临时文件 + Sync + Rename 降低崩溃损坏风险。
//崩溃恢复：Snapshot 和 Log 分别原子更新，但通过恢复时的边界检查处理两者更新之间的崩溃窗口。

//CRC校验用，文件头部的魔数标识符，区分不同版本的文件格式
//通过 Magic 区分文件格式，支持旧版本数据恢复。
constexpr uint32_t kHardMagicV1 = 0x48535431;  // HST1,旧版 HardState。
constexpr uint32_t kLogMagicV1 = 0x4c4f4731;   // LOG1.旧版日志
constexpr uint32_t kHardMagic = 0x48535432;    // HST2, CRC protected,新版 HardState。
constexpr uint32_t kLogMagicV2 = 0x4c4f4732;   // LOG2, CRC protected,增加 CRC 校验的日志。
constexpr uint32_t kLogMagic = 0x4c4f4733;     // LOG3, base index + CRC,增加日志起始索引和 CRC 校验的日志。
constexpr uint32_t kSnapshotMagic = 0x534e5031;  // SNP1,快照格式。

void AppendChecksum(std::string* data) {
  PutFixed32(data, crc32c::Mask(crc32c::Value(data->data(), data->size())));//对当前数据计算 CRC32C。对计算结果进行 Mask 处理。将校验值追加到数据末尾。
}

bool HasValidChecksum(const std::string& data) {
  if (data.size() < 4) return false;
  const uint32_t expected = DecodeFixed32(data.data() + data.size() - 4);
  const uint32_t actual = crc32c::Mask(
      crc32c::Value(data.data(), data.size() - 4));
  return expected == actual;
}//CRC32C 校验

Status ReadAll(Env* env, const std::string& path, std::string* out) {//读取文件内容到字符串 out 中
  std::unique_ptr<SequentialFile> file;
  Status s = env->NewSequentialFile(path, &file);
  if (!s.ok()) {
    return s;
  }
  out->clear();
  char buf[4096];
  while (true) {
    Slice frag;
	s = file->Read(sizeof(buf), &frag, buf);//读取文件内容到缓冲区 buf 中，并将读取的内容作为 Slice 返回给 frag。
    if (!s.ok()) {
      return s;
    }
	if (frag.empty()) {//读取到文件末尾，退出循环
      break;
    }
    out->append(frag.data(), frag.size());
  }
  return Status::OK();
}

Status WriteAtomic(Env* env, const std::string& path, const std::string& data) {//将数据写入文件，确保原子性。先写入临时文件，再重命名为目标文件。
  const std::string tmp = path + ".tmp";
  std::unique_ptr<WritableFile> file;
  Status s = env->NewWritableFile(tmp, &file);//创建临时文件
  if (!s.ok()) {
    return s;
  }
  s = file->Append(data);//写入完整数据
  if (!s.ok()) {
    return s;
  }
  s = file->Sync();//同步文件,负责增强断电后的持久性保证。
  if (!s.ok()) {
    return s;
  }
  s = file->Close();//关闭文件
  if (!s.ok()) {
    return s;
  }
  s = env->RenameFile(tmp, path);//重命名临时文件为目标文件，实现原子性写入。
  if (!s.ok()) return s;
  const size_t slash = path.find_last_of('/');//查找路径中最后一个斜杠的位置，获取目录路径
  const std::string dir = slash == std::string::npos ? "." : path.substr(0, slash);
  return env->SyncDir(dir);
}

}  // namespace

RaftStorage::RaftStorage(std::string dir) : dir_(std::move(dir)) {}

Status RaftStorage::EnsureDir() {
  Env* env = Env::Default();
  if (env->FileExists(dir_)) {
    return Status::OK();
  }
  return env->CreateDir(dir_);
}

Status RaftStorage::Load(Term* term, NodeId* voted_for,
                         LogIndex* log_base_index, Term* log_base_term,
                         std::vector<LogEntry>* entries, LogIndex* commit_index,
                         LogIndex* last_applied, Snapshot* snapshot) {//从磁盘恢复整个 Raft 状态.把之前保存的三个文件重新读取出来，还原成内存中的 Raft 状态。
  if (term == nullptr || voted_for == nullptr || log_base_index == nullptr ||
      log_base_term == nullptr || entries == nullptr ||
      commit_index == nullptr || last_applied == nullptr || snapshot == nullptr) {
    return Status::InvalidArgument("null out");
  }
  *term = 0;
  *voted_for = 0;
  *commit_index = 0;
  *last_applied = 0;
  *log_base_index = 0;
  *log_base_term = 0;
  entries->clear();
  *snapshot = Snapshot();

  Env* env = Env::Default();
  Status s = EnsureDir();
  if (!s.ok()) {
    return s;
  }

  if (env->FileExists(HardStatePath())) {//直接读取 HardState 文件，恢复任期、投票信息、提交索引和应用索引。
    std::string raw;
    s = ReadAll(env, HardStatePath(), &raw);
    if (!s.ok()) {
      return s;
    }
    if (raw.size() < 4 + 8 + 8 + 8 + 8) {
      return Status::Corruption("short hard_state");
    }
    const uint32_t magic = DecodeFixed32(raw.data());
    if (magic == kHardMagic) {
		if (raw.size() != 4 + 8 + 8 + 8 + 8 + 4 || !HasValidChecksum(raw))//HST2, CRC protected,新版 HardState。增加 CRC 校验的 HardState。
        return Status::Corruption("hard_state checksum");
    } else if (magic == kHardMagicV1) {
      if (raw.size() != 4 + 8 + 8 + 8 + 8)
        return Status::Corruption("bad HST1 size");
    } else {
      return Status::Corruption("bad hard_state magic");
    }
    *term = DecodeFixed64(raw.data() + 4);
    *voted_for = DecodeFixed64(raw.data() + 12);
    *commit_index = DecodeFixed64(raw.data() + 20);
    *last_applied = DecodeFixed64(raw.data() + 28);
  }
  // 读取 Snapshot 文件，恢复快照信息，包括快照包含的最后一条日志索引、任期和快照数据。
  if (env->FileExists(SnapshotPath())) {
    std::string raw;
    s = ReadAll(env, SnapshotPath(), &raw);
    if (!s.ok()) return s;
    if (raw.size() < 4 + 8 + 8 + 4 + 4 ||
        DecodeFixed32(raw.data()) != kSnapshotMagic ||
        !HasValidChecksum(raw)) {
      return Status::Corruption("bad Raft snapshot");
    }
    snapshot->last_included_index = DecodeFixed64(raw.data() + 4);
    snapshot->last_included_term = DecodeFixed64(raw.data() + 12);
    const uint32_t len = DecodeFixed32(raw.data() + 20);
    if (raw.size() != 24 + static_cast<size_t>(len) + 4) {
      return Status::Corruption("bad Raft snapshot length");
    }
    snapshot->data.assign(raw.data() + 24, len);
  }
  //读取 Log 文件，恢复日志条目，包括日志起始索引、起始任期和所有日志条目。
  if (env->FileExists(LogPath())) {
    std::string raw;
    s = ReadAll(env, LogPath(), &raw);
    if (!s.ok()) {
      return s;
    }
    if (raw.size() < 8) {
      return Status::Corruption("short raft.log");
    }
    const uint32_t magic = DecodeFixed32(raw.data());
    size_t checksum_bytes = 0;
    size_t header_bytes = 8;
    if (magic == kLogMagic) {
      checksum_bytes = 4;
      header_bytes = 24;
      if (raw.size() < header_bytes + checksum_bytes || !HasValidChecksum(raw))
        return Status::Corruption("raft.log checksum");
      *log_base_index = DecodeFixed64(raw.data() + 8);
      *log_base_term = DecodeFixed64(raw.data() + 16);
    } else if (magic == kLogMagicV2) {
      checksum_bytes = 4;
      if (raw.size() < 12 || !HasValidChecksum(raw))
        return Status::Corruption("raft.log checksum");
    } else if (magic != kLogMagicV1) {
      return Status::Corruption("bad raft.log magic");
    }
    const uint32_t n = DecodeFixed32(raw.data() + 4);
    Slice in(raw.data() + header_bytes,
             raw.size() - header_bytes - checksum_bytes);//取出日志主体，并将日志主体包装成一个 Slice。
    if (n > in.size() / 9) {
      return Status::Corruption("impossible raft.log entry count");
    }
    entries->reserve(n);
    for (uint32_t i = 0; i < n; ++i) {
      if (in.size() < 8) {
        return Status::Corruption("truncated log entry header");
      }
      LogEntry e;
	  e.term = DecodeFixed64(in.data());//取出日志条目的任期
	  in.remove_prefix(8);//移除日志条目头部的 8 个字节，准备读取日志条目的命令部分
      Slice cmd;
      if (!GetLengthPrefixedSlice(&in, &cmd)) {
		  return Status::Corruption("truncated log command");//取出日志条目的命令部分
      }
	  e.command.assign(cmd.data(), cmd.size());//将日志条目的命令部分赋值给日志条目结构体
	  entries->push_back(std::move(e));//将日志条目添加到日志条目集合中
    }
    if (!in.empty()) return Status::Corruption("trailing bytes in raft.log");
  }

  // Snapshot is installed before the compacted log. If a crash happens
  // between the two atomic replacements, trim the still-uncompacted log now.
  //Snapshot 会先安装，然后才保存压缩后的日志。如果两次原子替换之间发生崩溃，那么恢复时就需要修剪仍然没有压缩的旧日志。
  if (snapshot->last_included_index > *log_base_index) {
    const LogIndex delta = snapshot->last_included_index - *log_base_index;//计算快照比当前日志起始位置前进了多少条。
    bool boundary_matches = false;
    if (delta <= entries->size()) {
      boundary_matches =
          (delta == 0 ? *log_base_term
                      : (*entries)[static_cast<size_t>(delta - 1)].term) ==
          snapshot->last_included_term;
    }//检查边界任期
    if (boundary_matches) {
      entries->erase(entries->begin(),
                     entries->begin() + static_cast<std::ptrdiff_t>(delta));//直接删除已经被 Snapshot 包含的日志。
    } else {
      entries->clear();//保守地丢弃无法确认属于同一历史的日志。
    }
	*log_base_index = snapshot->last_included_index;//更新日志起始索引为快照包含的最后一条日志索引
	*log_base_term = snapshot->last_included_term;//更新日志起始任期为快照包含的最后一条日志任期
  }
  if (*log_base_index != snapshot->last_included_index ||
      *log_base_term != snapshot->last_included_term) {
    return Status::Corruption("log/snapshot boundary mismatch");
  }
  *commit_index = std::max(*commit_index, snapshot->last_included_index);//更新提交索引为快照包含的最后一条日志索引
  *last_applied = std::max(*last_applied, snapshot->last_included_index);//更新应用索引为快照包含的最后一条日志索引
  const LogIndex last_index =
      *log_base_index + static_cast<LogIndex>(entries->size());//计算当前最后一条日志的索引。
  if (*commit_index > last_index || *last_applied > *commit_index ||
      *commit_index < snapshot->last_included_index ||
      *last_applied < snapshot->last_included_index) {
    return Status::Corruption("invalid Raft commit/applied indexes");//有的提交了，但还没应用到状态机
  }
  return Status::OK();
}

Status RaftStorage::SaveHardState(Term term, NodeId voted_for,
                                  LogIndex commit_index,
                                  LogIndex last_applied) {
  Status s = EnsureDir();
  if (!s.ok()) {
    return s;
  }
  std::string raw;
  PutFixed32(&raw, kHardMagic);
  PutFixed64(&raw, term);
  PutFixed64(&raw, voted_for);
  PutFixed64(&raw, commit_index);
  PutFixed64(&raw, last_applied);
  AppendChecksum(&raw);
  return WriteAtomic(Env::Default(), HardStatePath(), raw);
}

Status RaftStorage::SaveLog(LogIndex log_base_index, Term log_base_term,
                            const std::vector<LogEntry>& entries) {
  Status s = EnsureDir();
  if (!s.ok()) {
    return s;
  }
  std::string raw;
  PutFixed32(&raw, kLogMagic);
  PutFixed32(&raw, static_cast<uint32_t>(entries.size()));
  PutFixed64(&raw, log_base_index);
  PutFixed64(&raw, log_base_term);
  for (const auto& e : entries) {
    PutFixed64(&raw, e.term);
    PutLengthPrefixedSlice(&raw, e.command);
  }
  AppendChecksum(&raw);
  return WriteAtomic(Env::Default(), LogPath(), raw);
}

Status RaftStorage::SaveSnapshot(const Snapshot& snapshot) {
  Status s = EnsureDir();
  if (!s.ok()) return s;
  if (snapshot.data.size() > static_cast<size_t>(UINT32_MAX)) {
    return Status::InvalidArgument("snapshot too large");
  }
  std::string raw;
  PutFixed32(&raw, kSnapshotMagic);
  PutFixed64(&raw, snapshot.last_included_index);
  PutFixed64(&raw, snapshot.last_included_term);
  PutFixed32(&raw, static_cast<uint32_t>(snapshot.data.size()));
  raw.append(snapshot.data);
  AppendChecksum(&raw);
  return WriteAtomic(Env::Default(), SnapshotPath(), raw);
}

}  // namespace raft
}  // namespace minikv
