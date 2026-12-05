#include "engine/db_impl.h"

#include "engine/compaction.h"
#include "engine/dbformat.h"
#include "engine/filename.h"
#include "engine/table.h"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <set>

namespace minikv {

DBImpl::DBImpl(const Options& options, std::string dbname)
    : options_(options),
      dbname_(std::move(dbname)),
      env_(Env::Default()) {}

DBImpl::~DBImpl() {
  if (!closed_) {
    Close().ok();
  }
}

Status DBImpl::PersistManifest() {
  std::vector<uint64_t> numbers;
  numbers.reserve(tables_.size());
  for (const auto& t : tables_) {
    numbers.push_back(t->number());
  }
  return PersistManifestWithTables(numbers, prev_log_number_);
}

Status DBImpl::PersistManifestWithTables(//将新的 WAL 文件编号和旧的 WAL 文件编号写入 Manifest 文件，确保数据库状态的一致性。
    const std::vector<uint64_t>& table_numbers, uint64_t prev_log_number) {
  VersionEdit edit;
  edit.next_file_number = next_file_number_;
  edit.last_sequence = last_sequence_;
  edit.log_number = log_number_;
  edit.prev_log_number = prev_log_number;
  edit.sst_numbers = table_numbers;
  return SaveManifest(env_, dbname_, edit);//将 VersionEdit 对象写入 Manifest 文件，确保数据库状态的一致性。
}

Status DBImpl::RotateMemTableLog(uint64_t new_log_number) {//创建一个新的 WAL 文件，并将当前 WAL 文件编号更新为新编号。
  const uint64_t old_log_number = log_number_;
  if (log_) {//如果当前 WAL Writer 存在，则需要先关闭它。
    Status s = log_->Sync();
    if (!s.ok()) {
      return s;
    }
    s = log_->Close();
    if (!s.ok()) {
      return s;
    }
	log_.reset();//先同步并关闭旧 WAL，然后再创建新的 WAL 文件，避免数据丢失。
  }

  log_number_ = new_log_number;//更新当前 WAL 文件编号为新编号。
  std::unique_ptr<WritableFile> file;
  Status s = env_->NewWritableFile(LogFileName(dbname_, log_number_), &file);//创建一个新的 WAL 文件，并将其包装为 WritableFile 对象。
  if (!s.ok()) {
    return s;
  }
  log_.reset(new WalWriter(std::move(file)));
  prev_log_number_ = old_log_number;
  return PersistManifest();//将新的 WAL 文件编号和旧的 WAL 文件编号写入 Manifest 文件，确保数据库状态的一致性。
}

Status DBImpl::Open() {//数据库如何启动
	//检查配置选项的合法性
  if (options_.write_buffer_size == 0) {
    return Status::InvalidArgument("write_buffer_size must be greater than zero");
  }
  if (!options_.disable_auto_compaction && options_.compaction_trigger < 2) {
    return Status::InvalidArgument("compaction_trigger must be at least two");
  }
  if (env_->FileExists(dbname_) && env_->FileIsDirectory(dbname_)) {
    if (options_.error_if_exists) {
      return Status::InvalidArgument("database already exists: " + dbname_);
    }
  } else {
    if (!options_.create_if_missing) {
      return Status::InvalidArgument("database missing: " + dbname_);
    }
    Status s = env_->CreateDir(dbname_);
    if (!s.ok()) {
      return s;
    }
  }

  mem_ = new MemTable();//创建 MemTable
  mem_->Ref();

  Status s = Recover();
  if (!s.ok()) {
    mem_->Unref();
    mem_ = nullptr;
    return s;
  }

  std::unique_ptr<WritableFile> file;
  s = env_->NewAppendableFile(LogFileName(dbname_, log_number_), &file);//打开当前 WAL
  if (!s.ok()) {
    mem_->Unref();
    mem_ = nullptr;
    return s;
  }
  log_.reset(new WalWriter(std::move(file)));

  // A previous WAL in the manifest means the process stopped during a Flush.
  // Consolidate both recovered logs before accepting new writes so a later
  // MemTable rotation never overwrites the outstanding previous-log slot.

  //如果上次程序在 Flush 过程中崩溃，Manifest 可能还记录着一个旧 WAL。
  //此时需要把恢复出来的数据先 Flush 成 SSTable，再正常接受新写入。
  if (prev_log_number_ != 0 && mem_->ApproximateMemoryUsage() > 0) {
    imm_ = mem_;
    mem_ = new MemTable();
    mem_->Ref();
    std::unique_lock<std::mutex> lock(mutex_);
    s = FlushImmTable(lock);
    if (!s.ok()) {
      mem_->Unref();
      mem_ = nullptr;
      imm_->Unref();
      imm_ = nullptr;
      return s;
    }
  }

  closed_ = false;
  shutting_down_ = false;
  bg_thread_ = std::thread(&DBImpl::BackgroundThreadMain, this);//启动后台线程，负责 Flush 和 Compaction
  return Status::OK();
}

Status DBImpl::Recover() {//如何从上次运行中恢复？
  VersionEdit edit;
  bool found = false;
  Status s = LoadManifest(env_, dbname_, &edit, &found);//1.首先查找是否存在 Manifest 文件，若存在则读取其中的内容，恢复数据库状态。
  if (!s.ok()) {
    return s;
  }

  if (found) {//如果找到了：恢复文件编号。恢复最新 Sequence。恢复当前 WAL 编号。恢复上一个 WAL 编号。根据 sst_numbers 打开所有有效 SSTable。
    next_file_number_ = std::max<uint64_t>(edit.next_file_number, 2);
    last_sequence_ = edit.last_sequence;
    log_number_ = std::max<uint64_t>(edit.log_number, 1);
    prev_log_number_ = edit.prev_log_number;
    for (uint64_t n : edit.sst_numbers) {
      std::unique_ptr<Table> table;
      s = Table::Open(env_, TableFileName(dbname_, n), &table);
      if (!s.ok()) {
        return s;
      }
      table->set_number(n);
      tables_.push_back(std::move(table));
    }
  } else {
    next_file_number_ = 2;
    log_number_ = 1;
    last_sequence_ = 0;
    s = PersistManifest();
    if (!s.ok()) {
      return s;
    }
  }

  SequenceNumber max_seq = last_sequence_;

  //2.再查找是否存在 WAL 文件，若存在则读取其中的内容，恢复 MemTable。
  //需要读取两个可能存在的 WAL：上一个 WAL&&当前 WAL。
  std::vector<uint64_t> logs;
  if (prev_log_number_ != 0) {
    logs.push_back(prev_log_number_);
  }
  logs.push_back(log_number_);
  for (uint64_t number : logs) {
    const std::string log_path = LogFileName(dbname_, number);
    if (!env_->FileExists(log_path)) {
      if (number == prev_log_number_) {
        return Status::Corruption("referenced previous WAL is missing");
      }
      std::unique_ptr<WritableFile> bootstrap_file;
      s = env_->NewWritableFile(log_path, &bootstrap_file);
      if (!s.ok()) return s;
	  WalWriter bootstrap(std::move(bootstrap_file));//创建一个新的 WAL 文件，确保数据库可以继续写入。
      s = bootstrap.Close();
      if (!s.ok()) return s;
      continue;
    }

    std::unique_ptr<SequentialFile> file;
    s = env_->NewSequentialFile(log_path, &file);
    if (!s.ok()) return s;
	WalReader reader(std::move(file));//创建一个 WAL 读取器，负责从 WAL 文件中读取写入记录。
    Slice record;
    std::string scratch;
    while (true) {
      Status read_status;
      if (!reader.ReadRecord(&record, &scratch, &read_status)) {
        if (!read_status.ok()) return read_status;
		break;//直到读取完所有记录
      }
      WriteBatch batch;
	  batch.SetContents(record);//将读取到的写入记录解析为 WriteBatch 对象，方便后续操作。
	  s = batch.InsertInto(mem_);//将读取到的写入记录插入到 MemTable 中，恢复数据库的内存状态。
      if (!s.ok()) return s;
      if (batch.Count() > 0) {
        const SequenceNumber end_seq =
            batch.Sequence() + static_cast<SequenceNumber>(batch.Count()) - 1;
        max_seq = std::max(max_seq, end_seq);
      }
    }
  }

  last_sequence_ = max_seq;
  return Status::OK();
}

void DBImpl::MaybeScheduleBackgroundWork() {
  if (shutting_down_ || !bg_error_.ok()) {
    return;
  }
  const bool need =
      (imm_ != nullptr) || NeedCompactionLocked();
  if (need) {
    bg_work_scheduled_ = true;
	cv_.notify_all();//唤醒后台线程，开始处理 Flush 或 Compaction。
  }
}

bool DBImpl::NeedCompactionLocked() const {
  if (options_.disable_auto_compaction) {
    return false;
  }
  std::vector<size_t> inputs;
  return PickSizeTieredCompaction(tables_, options_.compaction_trigger, &inputs);
}

void DBImpl::BackgroundThreadMain() {//后台线程的主函数，负责处理 Flush 和 Compaction。
  std::unique_lock<std::mutex> lock(mutex_);//加锁，保证线程安全。
  while (true) {
    while (!shutting_down_ && !bg_work_scheduled_) {
      cv_.wait(lock);
    }
    while (!shutting_down_ && bg_paused_for_test_) {
      cv_.wait(lock);
    }
    if (shutting_down_ && !bg_work_scheduled_ &&
        (imm_ == nullptr || !bg_error_.ok())) {
      break;
    }
    bg_work_scheduled_ = false;

    Status s = Status::OK();
    if (imm_ != nullptr) {
      s = FlushImmTable(lock);
    }
    if (s.ok()) {
      while (NeedCompactionLocked()) {
        s = CompactSizeTiered(lock);
        if (!s.ok()) {
          break;
        }
      }
    }//注意到是先flush再compaction！
    if (!s.ok() && bg_error_.ok()) {
      bg_error_ = s;
    }
    // 若仍有工作（例如 flush 后又满足 compaction），继续调度。
    MaybeScheduleBackgroundWork();
    cv_.notify_all();
  }
}

Status DBImpl::FlushImmTable(std::unique_lock<std::mutex>& lock) {//将 Immutable MemTable Flush 成 SSTable。
  if (imm_ == nullptr) {
    return Status::OK();
  }

  MemTable* imm = imm_;
  const uint64_t sst_number = next_file_number_++;
  const std::string fname = TableFileName(dbname_, sst_number);

  lock.unlock();//释放了数据库互斥锁。因为 Flush 操作可能比较耗时，若不释放锁，则会阻塞其他写入操作，影响数据库的性能。

  Status s = Status::OK();
  bool has_entries = false;
  {
    TableBuilder builder(env_, fname);
    std::unique_ptr<MemTable::Iterator> it(imm->NewIterator());
    it->SeekToFirst();
    while (it->Valid()) {
      has_entries = true;
      builder.Add(it->key(), it->value());//把 MemTable 中的数据逐条写入 SSTable。
      it->Next();
    }
	if (has_entries) {//如果 MemTable 中有数据，则完成 SSTable 的写入。
      s = builder.Finish();
    } else {
      s = builder.Abandon();
    }
  }

  std::unique_ptr<Table> table;
  if (s.ok() && has_entries) {
    s = Table::Open(env_, fname, &table);//打开新创建的 SSTable 文件，确保其可用。
    if (s.ok()) {
      table->set_number(sst_number);
    }
  }
  if (s.ok() && bg_hook_for_test_) bg_hook_for_test_("flush_sst_synced");//如果设置了测试钩子，则在 SSTable 写入完成后调用它，方便测试和调试。

  lock.lock();//重新获取数据库互斥锁，准备更新数据库状态。
  if (!s.ok()) {
    if (has_entries) {
      env_->DeleteFile(fname).ok();//如果 Flush 失败，则删除新创建的 SSTable 文件，避免留下无效文件。
    }
    return s;
  }

  if (has_entries) {//接下来，更新数据库状态：将新创建的 SSTable 添加到 tables_ 中，并更新 Manifest 文件，确保数据库状态的一致性。
    std::vector<uint64_t> new_tables;//创建一个新的 SSTable 编号集合，用于更新 Manifest 文件。
    new_tables.reserve(tables_.size() + 1);
    for (const auto& existing : tables_) {
      new_tables.push_back(existing->number());//把原有 SSTable 编号全部复制进去，再加入新文件：
    }
	new_tables.push_back(sst_number);//加入新创建的 SSTable 编号。
	s = PersistManifestWithTables(new_tables, /*prev_log_number=*/0);//将新的 SSTable 编号集合写入 Manifest 文件，确保数据库状态的一致性。
    if (!s.ok()) {
      env_->DeleteFile(fname).ok();
      return s;
    }
    if (bg_hook_for_test_) bg_hook_for_test_("flush_manifest_installed");
    tables_.push_back(std::move(table));//将新 SSTable 加入内存中的有效文件集合。
	const uint64_t obsolete_log = prev_log_number_;//记录旧的 WAL 文件编号，稍后删除它。
    prev_log_number_ = 0;
    if (obsolete_log != 0) {
      const std::string old_path = LogFileName(dbname_, obsolete_log);
      if (env_->FileExists(old_path)) {
        env_->DeleteFile(old_path).ok();
        env_->SyncDir(dbname_).ok();
      }
    }
  }

  //注意顺序：先FlushSST，再更新 Manifest，再删除旧的 WAL 文件，确保数据库状态的一致性。

  imm_->Unref();
  imm_ = nullptr;
  return Status::OK();
}

Status DBImpl::CompactSizeTiered(std::unique_lock<std::mutex>& lock) {//后台线程执行的 Compaction 操作，采用 Size-Tiered Compaction 策略。
  std::vector<size_t> input_idxs;
  if (!PickSizeTieredCompaction(tables_, options_.compaction_trigger,
                                &input_idxs)) {//input_idxs：需要进行 Compaction 的 SSTable 索引集合。
    return Status::OK();
  }//如果没有满足条件的 SSTable，则直接返回 OK。

  std::vector<Table*> inputs;
  std::vector<uint64_t> input_numbers;
  inputs.reserve(input_idxs.size());
  for (size_t idx : input_idxs) {
    inputs.push_back(tables_[idx].get());
    input_numbers.push_back(tables_[idx]->number());
  }

  const uint64_t out_number = next_file_number_++;//创建一个新的 SSTable 编号，用于存储 Compaction 后的结果。
  const std::string out_fname = TableFileName(dbname_, out_number);//创建一个新的 SSTable 文件名，用于存储 Compaction 后的结果。

  lock.unlock();//释放数据库互斥锁，允许其他写入操作继续进行。因为 Compaction 操作可能比较耗时，若不释放锁，则会阻塞其他写入操作，影响数据库的性能。
  Status s = CompactTables(env_, out_fname, inputs);
  std::unique_ptr<Table> out_table;
  if (s.ok()) {
    s = Table::Open(env_, out_fname, &out_table);
    if (s.ok()) {
      out_table->set_number(out_number);
    }
  }
  lock.lock();//在打开新 SSTable 文件后，重新获取数据库互斥锁，准备更新数据库状态。

  if (!s.ok()) {
    env_->DeleteFile(out_fname).ok();
    return s;
  }

  std::set<uint64_t> drop(input_numbers.begin(), input_numbers.end());//创建一个集合，存储需要删除的旧 SSTable 编号，方便后续删除操作。
  //有序，去重，自动排序
  std::vector<uint64_t> new_table_numbers;
  for (const auto& t : tables_) {
    if (drop.count(t->number()) == 0) {//如果当前 SSTable 不在需要删除的集合中，则保留它的编号。
      new_table_numbers.push_back(t->number());
    }
  }
  new_table_numbers.push_back(out_number);//将新创建的 SSTable 编号加入集合，准备更新 Manifest 文件。
  s = PersistManifestWithTables(new_table_numbers, prev_log_number_);
  if (!s.ok()) {
    env_->DeleteFile(out_fname).ok();
    return s;
  }
  if (bg_hook_for_test_) bg_hook_for_test_("compaction_manifest_installed");

  std::vector<std::unique_ptr<Table>> kept;//创建一个新的 SSTable 集合，用于存储保留的 SSTable 和新创建的 SSTable。
  kept.reserve(tables_.size() - input_numbers.size() + 1);
  for (auto& t : tables_) {
    if (drop.count(t->number()) == 0) {
		kept.push_back(std::move(t));//保留不需要删除的 SSTable。
    } else {
      const std::string old = TableFileName(dbname_, t->number());//删除旧的 SSTable 文件，释放磁盘空间。
      t.reset();
      env_->DeleteFile(old).ok();
    }
  }
  kept.push_back(std::move(out_table));
  tables_.swap(kept);

  env_->SyncDir(dbname_).ok();
  ++compaction_count_;
  return Status::OK();
}

Status DBImpl::MakeRoomForWrite(std::unique_lock<std::mutex>& lock) {//检查Memtable是否有空间写入新数据，如果没有则进行必要的 Flush 或 Compaction 操作。
  while (true) {
    if (!bg_error_.ok()) {
      return bg_error_;
    }
    if (mem_->ApproximateMemoryUsage() < options_.write_buffer_size) {//当前 MemTable 是否达到写入阈值。
      return Status::OK();
    }
	//如果达到阈值，则需要将当前 MemTable 转为 Immutable MemTable，并创建一个新的 MemTable。
    if (imm_ != nullptr) {
      MaybeScheduleBackgroundWork();//如果后台线程还在处理上一个 Immutable MemTable，则等待其完成。
	  cv_.wait(lock);//等待后台线程完成 Flush 后再继续写入。当前实现最多允许一个等待 Flush 的 Immutable MemTable。
      continue;
    }
    const uint64_t new_log = next_file_number_++;
	Status s = RotateMemTableLog(new_log);//创建一个新的 WAL 文件，并将当前 WAL 文件编号更新为新编号。
    if (!s.ok()) {
      return s;
    }
	imm_ = mem_;//将当前 MemTable 转为 Immutable MemTable，等待后台线程将其 Flush 成 SSTable。
	mem_ = new MemTable();//创建一个新的 MemTable，继续接受写入。
    mem_->Ref();
	MaybeScheduleBackgroundWork();//唤醒后台线程，开始处理 Flush。
    return Status::OK();
  }
}

Status DBImpl::Write(const WriteOptions& options, WriteBatch* updates) {//数据如何写入数据库？
  std::unique_lock<std::mutex> lock(mutex_);//加锁，保证写入操作的线程安全。
  if (closed_) {
    return Status::IOError("db is closed");
  }
  if (updates->Count() == 0) {
    return Status::OK();
  }

  Status s = MakeRoomForWrite(lock);//检查是否有空间
  if (!s.ok()) {
    return s;
  }

  const SequenceNumber seq = last_sequence_ + 1;
  updates->SetSequence(seq);

  s = log_->AddRecord(updates->Contents());//将写入记录写入 WAL 文件
  if (!s.ok()) {
    return s;
  }
  if (options.sync.value_or(options_.sync)) {//如果配置要求需要同步，则调用 WAL Writer 的 Sync 方法，将数据刷入磁盘。
    s = log_->Sync();
    if (!s.ok()) {
      return s;
    }
  }

  s = updates->InsertInto(mem_);//将写入记录插入到当前 MemTable 中，更新内存状态。
  if (!s.ok()) {
    return s;
  }
  last_sequence_ = seq + static_cast<SequenceNumber>(updates->Count()) - 1;
  return Status::OK();
  //注意到是先写入 WAL，再写入 MemTable。因为 WAL 是持久化的，而 MemTable 是内存中的数据结构，若先写入 MemTable 再写入 WAL，可能会出现 MemTable 中的数据还没来得及写入 WAL 就崩溃了，导致数据丢失。
}

Status DBImpl::Put(const WriteOptions& options, const Slice& key,
                   const Slice& value) {//数据如何写入数据库？
  if (key.empty()) {
    return Status::InvalidArgument("empty key is not allowed");
  }
  WriteBatch batch;
  batch.Put(key, value);
  return Write(options, &batch);
}

Status DBImpl::Delete(const WriteOptions& options, const Slice& key) {
  if (key.empty()) {
    return Status::InvalidArgument("empty key is not allowed");
  }
  WriteBatch batch;
  batch.Delete(key);
  return Write(options, &batch);
}

Status DBImpl::GetFromTables(const Slice& user_key, std::string* value) {
  bool any_found = false;
  SequenceNumber best_sequence = 0;
  Status best_status = Status::NotFound(user_key.ToString());
  std::string best_value;
  for (const auto& table : tables_) {
    bool found = false;
    SequenceNumber sequence = 0;
    std::string candidate;
    Status s = table->Get(user_key, last_sequence_, &candidate, &found,
                          &sequence);
    if (!s.ok() && !s.IsNotFound()) {
      return s;
    }
    if (found && (!any_found || sequence > best_sequence)) {
      any_found = true;
      best_sequence = sequence;
      best_status = s;
      best_value = std::move(candidate);
    }
  }
  if (!any_found) return Status::NotFound(user_key.ToString());
  if (best_status.ok()) *value = std::move(best_value);
  return best_status.IsNotFound() ? Status::NotFound(user_key.ToString())
                                  : best_status;
}

Status DBImpl::Get(const ReadOptions& /*options*/, const Slice& key,
                   std::string* value) {//数据如何从数据库中读取？
  std::lock_guard<std::mutex> lock(mutex_);//加锁，保证读取操作的线程安全。
  if (closed_) {
    return Status::IOError("db is closed");
  }
  //1.首先在 MemTable 中查找数据，如果找到了则直接返回。
  LookupKey lkey(key, last_sequence_);//创建一个 LookupKey 对象，包含用户键和最新的 Sequence Number，用于在 MemTable 和 SSTable 中查找数据。
  Status s = mem_->Get(lkey, value);
  if (s.ok()) {
    return s;
  }
  if (s.IsNotFound() && s.message() == "deleted") {
    return Status::NotFound(key.ToString());
  }
  //2.如果在 MemTable 中没有找到，则在 Immutable MemTable 中查找数据。
  if (imm_ != nullptr) {//如果存在 Immutable MemTable，则先在其中查找数据。
    s = imm_->Get(lkey, value);
    if (s.ok()) {
      return s;
    }
    if (s.IsNotFound() && s.message() == "deleted") {
      return Status::NotFound(key.ToString());
    }
  }
  //3.如果在 MemTable 和 Immutable MemTable 中都没有找到，则在 SSTable 中查找数据。
  return GetFromTables(key, value);//如果在 MemTable 和 Immutable MemTable 中都没有找到，则在 SSTable 中查找数据。
  //当前 MemTable 包含最新写入。Immutable MemTable 包含上一轮尚未落盘的数据。SSTable 保存更早的磁盘数据。由新到旧的顺序查找，确保返回最新版本的数据。
}

void DBImpl::WaitForBackgroundForTest() {
  std::unique_lock<std::mutex> lock(mutex_);
  for (;;) {
    MaybeScheduleBackgroundWork();
    if (imm_ == nullptr && !bg_work_scheduled_ && !NeedCompactionLocked()) {
      break;
    }
    cv_.wait_for(lock, std::chrono::milliseconds(50));
  }
}

void DBImpl::SetBackgroundPausedForTest(bool paused) {
  std::lock_guard<std::mutex> lock(mutex_);
  bg_paused_for_test_ = paused;
  if (!paused) cv_.notify_all();
}

void DBImpl::SetBackgroundHookForTest(
    std::function<void(const char*)> hook) {
  std::lock_guard<std::mutex> lock(mutex_);
  bg_hook_for_test_ = std::move(hook);
}

size_t DBImpl::SstCountForTest() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return tables_.size();
}

uint64_t DBImpl::CompactionCountForTest() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return compaction_count_;
}

Status DBImpl::Close() {
  {
    std::unique_lock<std::mutex> lock(mutex_);
    if (closed_) {
      return Status::OK();
    }
    // The active MemTable remains protected by its WAL. Closing does not need
    // to turn a normal shutdown into a Flush transaction.
	MaybeScheduleBackgroundWork();//唤醒后台线程，开始处理 Flush 或 Compaction。
    while (bg_error_.ok() &&
		(imm_ != nullptr || bg_work_scheduled_ || NeedCompactionLocked())) {//等待后台线程完成所有 Flush 和 Compaction 操作，确保数据库状态的一致性。
      MaybeScheduleBackgroundWork();
      cv_.wait_for(lock, std::chrono::milliseconds(50));
    }

	shutting_down_ = true;//标记数据库正在关闭，通知后台线程退出。
    cv_.notify_all();
  }

  if (bg_thread_.joinable()) {
	  bg_thread_.join();//等待后台线程退出，确保所有资源都被正确释放。
  }

  std::lock_guard<std::mutex> lock(mutex_);
  Status s = Status::OK();
  if (log_) {//如果当前 WAL Writer 存在，则需要先同步并关闭它，确保所有写入都被持久化到磁盘。
    Status sync = log_->Sync();
    Status close = log_->Close();
    if (!sync.ok()) {
      s = sync;
    } else if (!close.ok()) {
      s = close;
    }
    log_.reset();
  }
  if (mem_) {//如果当前 MemTable 存在，则需要释放它的引用，确保内存被正确释放。
    mem_->Unref();
    mem_ = nullptr;
  }
  if (imm_) {//如果当前 Immutable MemTable 存在，则需要释放它的引用，确保内存被正确释放。
    imm_->Unref();
    imm_ = nullptr;
  }
  tables_.clear();
  closed_ = true;
  if (!s.ok()) {
    return s;
  }
  return bg_error_;
}

Status DB::Open(const Options& options, const std::string& name, DB** dbptr) {
  *dbptr = nullptr;
  DBImpl* impl = new DBImpl(options, name);
  Status s = impl->Open();
  if (!s.ok()) {
    delete impl;
    return s;
  }
  *dbptr = impl;
  return Status::OK();
}

}  // namespace minikv
