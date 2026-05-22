# Concurrency Control Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add thread-safe mutex and cross-process fcntl file locking to protect write operations.

**Architecture:** Two-layer protection — `std::mutex` for in-process thread safety, `fcntl` advisory lock on `<db>.lock` file for cross-process mutual exclusion. File lock is acquired per-write in auto-commit mode, and held across the full transaction in explicit mode.

**Tech Stack:** C++20, POSIX fcntl, std::mutex, spdlog

---

### Task 1: FileLock and FileLockGuard classes

**Files:**
- Create: `include/sqllite/file_lock.hpp`
- Create: `src/storage/file_lock.cpp`

- [ ] **Step 1: Write the header**

Create `include/sqllite/file_lock.hpp`:

```cpp
#pragma once

#include "sqllite/result.hpp"

#include <filesystem>

namespace sqllite {

class FileLock {
public:
  explicit FileLock(std::filesystem::path dbPath);
  ~FileLock();

  [[nodiscard]] Status tryLock();
  void unlock();
  [[nodiscard]] bool isLocked() const;

  FileLock(const FileLock&) = delete;
  FileLock& operator=(const FileLock&) = delete;

private:
  int fd_ = -1;
  bool locked_ = false;
  std::filesystem::path lockPath_;
};

class FileLockGuard {
public:
  explicit FileLockGuard(FileLock& lock) : lock_(lock) { lock_.tryLock(); }
  ~FileLockGuard() { if (lock_.isLocked()) lock_.unlock(); }

  FileLockGuard(const FileLockGuard&) = delete;
  FileLockGuard& operator=(const FileLockGuard&) = delete;

  [[nodiscard]] bool acquired() const { return lock_.isLocked(); }

private:
  FileLock& lock_;
};

} // namespace sqllite
```

- [ ] **Step 2: Write the implementation**

Create `src/storage/file_lock.cpp`:

```cpp
#include "sqllite/file_lock.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <cstring>
#include <string>

namespace sqllite {

FileLock::FileLock(std::filesystem::path dbPath)
  : lockPath_(std::move(dbPath))
{
  lockPath_ += ".lock";
}

FileLock::~FileLock()
{
  if (locked_) {
    unlock();
  }
  if (fd_ >= 0) {
    ::close(fd_);
  }
}

Status FileLock::tryLock()
{
  if (locked_) {
    return Status::ok();
  }

  if (fd_ < 0) {
    fd_ = ::open(lockPath_.c_str(), O_WRONLY | O_CREAT, 0644);
    if (fd_ < 0) {
      return Status::error("failed to create lock file: " + std::string(std::strerror(errno)));
    }
  }

  struct flock fl;
  std::memset(&fl, 0, sizeof(fl));
  fl.l_type = F_WRLCK;
  fl.l_whence = SEEK_SET;
  fl.l_start = 0;
  fl.l_len = 0;

  if (::fcntl(fd_, F_SETLK, &fl) == -1) {
    return Status::error("database is locked");
  }

  locked_ = true;
  return Status::ok();
}

void FileLock::unlock()
{
  if (!locked_ || fd_ < 0) {
    return;
  }

  struct flock fl;
  std::memset(&fl, 0, sizeof(fl));
  fl.l_type = F_UNLCK;
  fl.l_whence = SEEK_SET;
  fl.l_start = 0;
  fl.l_len = 0;

  ::fcntl(fd_, F_SETLK, &fl);
  locked_ = false;
}

bool FileLock::isLocked() const
{
  return locked_;
}

} // namespace sqllite
```

- [ ] **Step 3: Update CMakeLists.txt**

Add `src/storage/file_lock.cpp` to the `sqllite_core` source list in `CMakeLists.txt`:

```cmake
add_library(
  sqllite_core
  src/btree.cpp
  src/index.cpp
  src/catalog/catalog.cpp
  src/cli/repl.cpp
  src/executor/executor.cpp
  src/parser/parser.cpp
  src/date.cpp
  src/storage/database.cpp
  src/storage/serializer.cpp
  src/storage/file_lock.cpp
  src/types.cpp
)
```

- [ ] **Step 4: Build to verify compilation**

```bash
cmake --build build
```

Expected: clean build, no errors.

- [ ] **Step 5: Commit**

```bash
git add include/sqllite/file_lock.hpp src/storage/file_lock.cpp CMakeLists.txt
git commit -m "feat: add FileLock and FileLockGuard for cross-process write locking"
```

---

### Task 2: Add mutex and FileLock to Database, lock write methods

**Files:**
- Modify: `include/sqllite/database.hpp`
- Modify: `src/storage/database.cpp`

- [ ] **Step 1: Update database.hpp**

Add includes and members to `include/sqllite/database.hpp`:

Add after `#include "sqllite/types.hpp"`:

```cpp
#include "sqllite/file_lock.hpp"
```

Add `#include <mutex>` to the includes block.

Add two new private members after `std::optional<TransactionState> transactionState_;`:

```cpp
  std::mutex writeMutex_;
  FileLock fileLock_;
```

- [ ] **Step 2: Update database.cpp includes**

In `src/storage/database.cpp`, after the existing `#include "sqllite/database.hpp"` line (which now transitively includes file_lock.hpp), add no new includes — `database.hpp` pulls in `file_lock.hpp`.

Remove the existing `#include <fcntl.h>` and `#include <unistd.h>` since they'll no longer be needed directly in database.cpp (the file_lock.cpp handles fcntl).

- [ ] **Step 3: Update Database constructor to initialize fileLock_**

The `FileLock` default constructor doesn't exist — it needs `dbPath`. The constructor currently is:

```cpp
Database::Database(std::filesystem::path path)
  : path_(std::move(path))
{
}
```

Change to use member initializer list properly. Since `fileLock_` needs the path, and `path_` is moved, initialize both from the original parameter. But `path_` is a member that gets the moved value. We need to save the path first. Change to:

```cpp
Database::Database(std::filesystem::path path)
  : path_(std::move(path)),
    fileLock_(path_)
{
}
```

Wait — after `std::move(path)`, `path` is in valid but unspecified state. We need to construct `fileLock_` before moving. Use the copy:

```cpp
Database::Database(std::filesystem::path path)
  : fileLock_(path),
    path_(std::move(path))
{
}
```

Member initialization order follows declaration order, not initializer list order. `path_` is declared before `fileLock_`, so we must initialize `path_` first or use a copy. The safest:

```cpp
Database::Database(std::filesystem::path path)
  : path_(path),
    fileLock_(path),
    catalog_(),
    indexManager_(),
    inTransaction_(false)
{
}
```

Actually `path_` doesn't need to be moved. The `open()` method passes `std::move(path)` but a copy is fine for a filesystem path. Let me just copy:

```cpp
Database::Database(std::filesystem::path path)
  : path_(std::move(path)),
    fileLock_(path_)
{
}
```

This works because `path_` is initialized first (declaration order), then `fileLock_` uses `path_` which is already constructed.

- [ ] **Step 4: Lock auto-commit write methods**

In `src/storage/database.cpp`, wrap each write method's body in `std::lock_guard` and `FileLockGuard`.

**createTable** (lines 114-130):

```cpp
Status Database::createTable(TableDefinition table)
{
  std::lock_guard<std::mutex> lock(writeMutex_);
  SQLLITE_LOG_DEBUG("Database::createTable: table={}", table.name);
  const auto tableName = table.name;
  const auto status = catalog_.createTable(std::move(table));
  if (!status.isOk()) {
    SQLLITE_LOG_WARN("createTable failed: {}", status.message());
    return status;
  }

  rows_[tableName] = {};
  nextRowId_[tableName] = 1;
  if (inTransaction_) {
    return Status::ok();
  }

  FileLockGuard fileLock(fileLock_);
  if (!fileLock.acquired()) {
    return Status::error("database is locked");
  }
  return save();
}
```

**insert** (lines 132-201):

Add `std::lock_guard<std::mutex> lock(writeMutex_);` as the first line.
Before the `if (inTransaction_) { return Status::ok(); } return save();` at the end (lines 197-200), add:

```cpp
  FileLockGuard fileLock(fileLock_);
  if (!fileLock.acquired()) {
    return Status::error("database is locked");
  }
```

So the end becomes:

```cpp
  if (inTransaction_) {
    return Status::ok();
  }
  FileLockGuard fileLock(fileLock_);
  if (!fileLock.acquired()) {
    return Status::error("database is locked");
  }
  return save();
```

**createIndex** (lines 257-307):

Add `std::lock_guard<std::mutex> lock(writeMutex_);` as the first line.
Before the `if (inTransaction_) { return Status::ok(); } return save();` blocks (there are two — lines 287-290 and 303-306), add `FileLockGuard` before each `save()`.

Actually, the simpler approach: add the `FileLockGuard` right before each `save()` call that happens outside a transaction. The early-return path at line 287-290 and the final return at line 303-306.

Change line 290 from:
```cpp
    return save();
```
to:
```cpp
    FileLockGuard fileLock(fileLock_);
    if (!fileLock.acquired()) {
      return Status::error("database is locked");
    }
    return save();
```

And change line 306 from:
```cpp
  return save();
```
to:
```cpp
  FileLockGuard fileLock(fileLock_);
  if (!fileLock.acquired()) {
    return Status::error("database is locked");
  }
  return save();
```

**deleteRows** (lines 317-429):

Add `std::lock_guard<std::mutex> lock(writeMutex_);` as the first line.
Before line 422 (`saveStatus = save();`), add:

```cpp
    FileLockGuard fileLock(fileLock_);
    if (!fileLock.acquired()) {
      return Result<std::size_t>::failure("database is locked");
    }
```

**updateRows** (lines 431-652):

Add `std::lock_guard<std::mutex> lock(writeMutex_);` as the first line.
Before line 645 (`saveStatus = save();`), add:

```cpp
    FileLockGuard fileLock(fileLock_);
    if (!fileLock.acquired()) {
      return Result<std::size_t>::failure("database is locked");
    }
```

- [ ] **Step 5: Lock transaction methods**

**beginTransaction** (lines 57-72):

```cpp
Status Database::beginTransaction()
{
  std::lock_guard<std::mutex> lock(writeMutex_);
  if (inTransaction_) {
    return Status::error("cannot start a transaction while one is already active");
  }

  auto lockStatus = fileLock_.tryLock();
  if (!lockStatus.isOk()) {
    return lockStatus;
  }

  TransactionState snapshot;
  snapshot.rows = rows_;
  snapshot.nextRowId = nextRowId_;
  snapshot.catalog = catalog_;
  snapshot.indexManager = std::make_unique<IndexManager>(indexManager_.clone());

  inTransaction_ = true;
  transactionState_ = std::move(snapshot);
  return Status::ok();
}
```

**commitTransaction** (lines 74-86):

```cpp
Status Database::commitTransaction()
{
  std::lock_guard<std::mutex> lock(writeMutex_);
  if (!inTransaction_) {
    return Status::error("no active transaction");
  }

  const auto saveStatus = save();
  if (saveStatus.isOk()) {
    transactionState_.reset();
    inTransaction_ = false;
    fileLock_.unlock();
  }
  return saveStatus;
}
```

**rollbackTransaction** (lines 88-101):

```cpp
Status Database::rollbackTransaction()
{
  std::lock_guard<std::mutex> lock(writeMutex_);
  if (!inTransaction_ || !transactionState_.has_value()) {
    return Status::error("no active transaction");
  }

  rows_ = std::move(transactionState_->rows);
  nextRowId_ = std::move(transactionState_->nextRowId);
  catalog_ = std::move(transactionState_->catalog);
  indexManager_.setFromClone(*transactionState_->indexManager);
  transactionState_.reset();
  inTransaction_ = false;
  fileLock_.unlock();
  return Status::ok();
}
```

- [ ] **Step 6: Build and run existing tests**

```bash
cmake --build build && ctest --test-dir build
```

Expected: all existing tests pass.

- [ ] **Step 7: Commit**

```bash
git add include/sqllite/database.hpp src/storage/database.cpp
git commit -m "feat: add mutex and file lock to Database write paths"
```

---

### Task 3: Concurrency tests

**Files:**
- Create: `tests/concurrency_tests.cpp`
- Modify: `tests/test_main.cpp`

- [ ] **Step 1: Write concurrency tests**

Create `tests/concurrency_tests.cpp`:

```cpp
#include "sqllite/database.hpp"

#include <cassert>
#include <chrono>
#include <filesystem>
#include <string>
#include <thread>

namespace {

std::filesystem::path makeTestDatabasePath()
{
  const auto suffix = std::chrono::steady_clock::now().time_since_epoch().count();
  return std::filesystem::temp_directory_path() / ("sqllite_concurrency_test_" + std::to_string(suffix) + ".db");
}

void singleThreadedWritesSucceed()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::TableDefinition table{
    "users",
    { {
      { "id", sqllite::DataType::Integer },
      { "name", sqllite::DataType::Text },
    } }
  };
  assert(database.value().createTable(std::move(table)).isOk());
  assert(database.value().insert("users", { { std::int64_t{1}, std::string("alice") } }).isOk());
  assert(database.value().insert("users", { { std::int64_t{2}, std::string("bob") } }).isOk());

  auto rows = database.value().selectAll("users");
  assert(rows.isOk());
  assert(rows.value().size() == 2);

  std::filesystem::remove(path);
  std::filesystem::remove(path.string() + ".lock");
}

void transactionHoldsFileLock()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  auto db1 = sqllite::Database::open(path);
  assert(db1.isOk());

  sqllite::TableDefinition table{
    "users",
    { {
      { "id", sqllite::DataType::Integer },
    } }
  };
  assert(db1.value().createTable(std::move(table)).isOk());

  assert(db1.value().beginTransaction().isOk());
  assert(db1.value().insert("users", { { std::int64_t{1} } }).isOk());

  auto db2 = sqllite::Database::open(path);
  assert(db2.isOk());

  auto status = db2.value().insert("users", { { std::int64_t{2} } });
  assert(!status.isOk());

  assert(db1.value().commitTransaction().isOk());

  std::filesystem::remove(path);
  std::filesystem::remove(path.string() + ".lock");
}

void commitReleasesLockForSubsequentWriter()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  {
    auto db1 = sqllite::Database::open(path);
    assert(db1.isOk());

    sqllite::TableDefinition table{
      "users",
      { {
        { "id", sqllite::DataType::Integer },
      } }
    };
    assert(db1.value().createTable(std::move(table)).isOk());

    assert(db1.value().beginTransaction().isOk());
    assert(db1.value().insert("users", { { std::int64_t{1} } }).isOk());
    assert(db1.value().commitTransaction().isOk());
  }

  {
    auto db2 = sqllite::Database::open(path);
    assert(db2.isOk());

    auto status = db2.value().insert("users", { { std::int64_t{2} } });
    assert(status.isOk());

    auto rows = db2.value().selectAll("users");
    assert(rows.isOk());
    assert(rows.value().size() == 2);
  }

  std::filesystem::remove(path);
  std::filesystem::remove(path.string() + ".lock");
}

void rollbackReleasesLockForSubsequentWriter()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  {
    auto db1 = sqllite::Database::open(path);
    assert(db1.isOk());

    sqllite::TableDefinition table{
      "users",
      { {
        { "id", sqllite::DataType::Integer },
      } }
    };
    assert(db1.value().createTable(std::move(table)).isOk());
    assert(db1.value().insert("users", { { std::int64_t{1} } }).isOk());

    assert(db1.value().beginTransaction().isOk());
    assert(db1.value().insert("users", { { std::int64_t{2} } }).isOk());
    assert(db1.value().rollbackTransaction().isOk());
  }

  {
    auto db2 = sqllite::Database::open(path);
    assert(db2.isOk());

    auto status = db2.value().insert("users", { { std::int64_t{3} } });
    assert(status.isOk());

    auto rows = db2.value().selectAll("users");
    assert(rows.isOk());
    assert(rows.value().size() == 2);
  }

  std::filesystem::remove(path);
  std::filesystem::remove(path.string() + ".lock");
}

void concurrentThreadedWritesNoDataCorruption()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  auto db = sqllite::Database::open(path);
  assert(db.isOk());

  sqllite::TableDefinition table{
    "counter",
    { {
      { "value", sqllite::DataType::Integer },
    } }
  };
  assert(db.value().createTable(std::move(table)).isOk());

  std::thread t1([&db]() {
    for (int i = 0; i < 50; ++i) {
      db.value().insert("counter", { { std::int64_t{i * 2} } });
    }
  });

  std::thread t2([&db]() {
    for (int i = 0; i < 50; ++i) {
      db.value().insert("counter", { { std::int64_t{i * 2 + 1} } });
    }
  });

  t1.join();
  t2.join();

  auto rows = db.value().selectAll("counter");
  assert(rows.isOk());
  assert(rows.value().size() == 100);

  std::filesystem::remove(path);
  std::filesystem::remove(path.string() + ".lock");
}

} // namespace

void runConcurrencyTests()
{
  singleThreadedWritesSucceed();
  transactionHoldsFileLock();
  commitReleasesLockForSubsequentWriter();
  rollbackReleasesLockForSubsequentWriter();
  concurrentThreadedWritesNoDataCorruption();
}
```

- [ ] **Step 2: Update test_main.cpp**

Add declaration and call in `tests/test_main.cpp`:

After `void runExecutorTests();`, add:
```cpp
void runConcurrencyTests();
```

In `main()`, after `runExecutorTests();`, add:
```cpp
  runConcurrencyTests();
```

- [ ] **Step 3: Build and run all tests**

```bash
cmake --build build && ctest --test-dir build
```

Expected: all tests pass including the new concurrency tests.

Note: `concurrentThreadedWritesNoDataCorruption` tests the mutex. The `transactionHoldsFileLock` tests the fcntl lock.

- [ ] **Step 4: Commit**

```bash
git add tests/concurrency_tests.cpp tests/test_main.cpp
git commit -m "test: add concurrency tests for mutex and file lock"
```

---

### Task 4: Update CLAUDE.md documentation

**Files:**
- Modify: `CLAUDE.md`

- [ ] **Step 1: Update the overview**

In `CLAUDE.md`, update the "Overview" section to mention concurrency:

```
`sqllite` is a C++20 SQLite clone for learning database internals. Current scope is CLI MVP: CREATE TABLE, CREATE UNIQUE INDEX, INSERT, SELECT, UPDATE, DELETE with single-condition WHERE, BEGIN/COMMIT/ROLLBACK transactions, single-file persistence, B+Tree-backed unique index lookups, and concurrency protection.
```

- [ ] **Step 2: Update the architecture diagram**

Add the new components to the architecture diagram. Change:

```
       └─ Database (src/storage/database.cpp)
            ├─ Catalog (src/catalog/catalog.cpp)       → table metadata
            ├─ rows_                                   → map<table, map<RowId, Row>>
            ├─ TransactionState                         → BEGIN snapshot / ROLLBACK restore
            ├─ save()/load()                            → text file persistence
            └─ IndexManager (src/index.cpp)
                 └─ BPlusTree (src/btree.cpp)           → unique index storage
```

To:

```
       └─ Database (src/storage/database.cpp)
            ├─ Catalog (src/catalog/catalog.cpp)       → table metadata
            ├─ rows_                                   → map<table, map<RowId, Row>>
            ├─ TransactionState                         → BEGIN snapshot / ROLLBACK restore
            ├─ writeMutex_ / fileLock_                  → thread + process concurrency
            ├─ save()/load()                            → text file persistence
            └─ IndexManager (src/index.cpp)
                 └─ BPlusTree (src/btree.cpp)           → unique index storage
```

- [ ] **Step 3: Update the SQL subset section**

Change "Not yet supported" to remove "concurrency" from the list:

```
Not yet supported: `AND`/`OR`, projections, expressions (including `UPDATE count = count - 1`), non-unique indexes, multi-column indexes, and `DROP INDEX`.
```

- [ ] **Step 4: Add concurrency documentation section**

Add after the "Index behavior" section:

```
### Concurrency

- All write operations are protected by a `std::mutex` (in-process thread safety) and a POSIX `fcntl` advisory file lock (cross-process mutual exclusion).
- In auto-commit mode, each write acquires and releases the file lock per-operation.
- In explicit transaction mode, `BEGIN` acquires the file lock which is held until `COMMIT` or `ROLLBACK`.
- `Database::open()` does not acquire any lock — reads operate on in-memory data without locking.
- A second writer that cannot acquire the file lock receives a "database is locked" error.
```

- [ ] **Step 5: Commit**

```bash
git add CLAUDE.md
git commit -m "docs: update CLAUDE.md with concurrency information"
```
