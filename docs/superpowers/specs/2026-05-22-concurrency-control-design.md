# 并发控制设计文档

## 背景

当前 `sqllite` 没有任何并发保护机制。多个线程同时写入同一个 `Database` 对象会破坏内存状态；多个进程同时写入同一个数据库文件会破坏磁盘文件。本文档描述 P0 并发控制实现。

## 方案

采用两层保护：

1. **进程内线程安全**：`Database` 内部持有 `std::mutex`，保护所有写操作
2. **跨进程互斥**：通过 `fcntl` 在 `<db>.lock` 文件上获取独占写锁

读操作不加锁。每个进程拥有独立的内存副本，读取本地数据是安全的。

## 架构

```
Write Operation (insert/update/delete/createTable/begin/commit/rollback)
  │
  ├── std::lock_guard(writeMutex_)     ← 进程内线程互斥
  │
  ├── FileLock::tryLock()              ← 跨进程互斥 (fcntl F_WRLCK)
  │     └── 获取失败 → 返回错误 "database is locked"
  │
  ├── execute write...
  │
  └── FileLock::unlock()               ← 释放文件锁
```

文件锁的获取时机：

- **自动提交模式**：每次写操作开始时获取，写入完成后释放
- **事务模式**：`BEGIN` 时获取，`COMMIT`/`ROLLBACK` 时释放

`Database::open()` 不获取文件锁，读取不需要锁。

## 组件

### FileLock 类

```cpp
class FileLock {
public:
  explicit FileLock(std::filesystem::path dbPath);
  ~FileLock();
  Status tryLock();    // 非阻塞获取独占锁
  void unlock();       // 释放锁
  bool isLocked() const;
  FileLock(const FileLock&) = delete;
  FileLock& operator=(const FileLock&) = delete;
private:
  int fd_;             // -1 when not opened
  bool locked_;
  std::filesystem::path lockPath_;
};
```

额外提供一个 RAII guard 用于自动释放：

```cpp
class FileLockGuard {
public:
  explicit FileLockGuard(FileLock& lock) : lock_(lock) { lock_.tryLock(); }
  ~FileLockGuard() { if (lock_.isLocked()) lock_.unlock(); }
  FileLockGuard(const FileLockGuard&) = delete;
  FileLockGuard& operator=(const FileLockGuard&) = delete;
  bool acquired() const { return lock_.isLocked(); }
private:
  FileLock& lock_;
};
```

- 锁文件路径为 `<db>.lock`
- 使用 POSIX `fcntl` + `F_SETLK` + `F_WRLCK`
- 不创建 `std::ifstream`/`std::ofstream`，仅用 `open()` + `fcntl()`
- 析构函数自动释放锁（如果仍持有）

### Database 改动

- 新增成员 `std::mutex writeMutex_`
- 新增成员 `FileLock fileLock_`
- 写方法统一模式：
  1. `std::lock_guard` 锁定 `writeMutex_`
  2. `FileLockGuard` 获取文件锁（自动释放）
  3. 执行写入逻辑（如果文件锁获取失败，提前返回错误）

事务路径特殊处理（不用 RAII guard，需要精确控制锁生命周期）：

- `beginTransaction()`：获取文件锁（失败则返回 "database is locked" 且不设置 `inTransaction_`），成功后保持到事务结束
- `commitTransaction()`：执行 `save()` 后释放文件锁
- `rollbackTransaction()`：恢复快照后释放文件锁

自动提交写操作：使用 `FileLockGuard` RAII 自动获取/释放。

## 文件变更

| 文件 | 变更 |
|---|---|
| `include/sqllite/file_lock.hpp` | 新增 |
| `src/storage/file_lock.cpp` | 新增 |
| `include/sqllite/database.hpp` | 添加 mutex 和 FileLock 成员 |
| `src/storage/database.cpp` | 写路径加锁 |
| `CMakeLists.txt` | 添加 file_lock.cpp |
| `tests/concurrency_tests.cpp` | 新增并发测试 |
| `tests/test_main.cpp` | 添加 runConcurrencyTests() |

## 测试

- **多线程并发写**：两个线程同时插入数据，验证无数据损坏
- **锁竞争**：两个 `Database::open` 同一文件，一个在事务中写入，第二个尝试写入应返回 locked 错误
- **事务持有锁**：BEGIN 后第二个进程写入失败，COMMIT 后可以写入
- **正常单线程不受影响**：现有测试全部通过
