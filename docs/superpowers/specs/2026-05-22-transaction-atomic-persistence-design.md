# Transaction & Atomic Persistence Design

## Problem

`sqllite` currently lacks transaction support. Each write operation (`insert`, `delete`, `update`, `createTable`, `createIndex`) immediately calls `save()`, which directly truncates and rewrites the database file. This means:

1. Multi-step operations (like borrowing a book) cannot be atomic — failure mid-way leaves half-written state.
2. A crash during `save()` can corrupt the database file.
3. There's no way to roll back unwanted changes.

## Design Decisions

### Transaction: In-Memory Snapshot (Approach A)

Since the entire database is already in-memory, `BEGIN` captures a deep copy of all mutable state. Transaction writes modify the live in-memory state normally. `COMMIT` flushes to disk and discards the snapshot. `ROLLBACK` replaces live state with the snapshot copy.

This is simple, correct, and sufficient for the current in-memory database architecture. It can evolve to a change-log approach when the database grows beyond memory.

**Deep copy requirement**: `BPlusTree` contains `std::unique_ptr<BTreeNode>` and raw `nextLeaf` pointers, so it is not copyable by default. We add a `clone()` method that performs a recursive deep copy of the tree, correctly relinking `nextLeaf` pointers across all cloned leaves. This enables `TransactionState` to hold a full snapshot of `IndexManager` including B+Tree state.

### Atomic Persistence: Temp File + fsync + Rename

Instead of writing directly to the database file path, `save()` writes to a `.tmp` file, flushes and fsyncs, then atomically renames it. This prevents corruption on crash.

### Scope

- Single connection, single transaction at a time.
- No nested transactions — returns explicit error.
- Non-transaction writes remain compatible (treated as auto-commit: in-memory change + immediate `save()`).
- No concurrency/multi-connection support in this milestone (that's P0 #3).

## Architecture

### 1. TransactionState struct

Holds a snapshot of all mutable database state:

```cpp
struct TransactionState {
  std::map<std::string, std::map<RowId, Row>> rows;
  std::map<std::string, RowId> nextRowId;
  Catalog catalog;
  IndexManager indexManager;
};
```

### 2. Database class changes

Three new fields:

```cpp
std::optional<TransactionState> transactionState_;  // snapshot when BEGIN
bool inTransaction_ = false;
```

Three new methods:

```cpp
Status beginTransaction();
Status commitTransaction();
Status rollbackTransaction();
```

### 3. save() changes

Replace direct file write with:

1. Write to `<db>.tmp`
2. Flush and fsync the temp file
3. Atomic rename: `<db>.tmp` -> `<db>`
4. fsync parent directory

### 3b. Conditional save() in write methods

All write methods (`createTable`, `insert`, `deleteRows`, `updateRows`, `createIndex`) currently call `save()` unconditionally. During a transaction, `save()` must be skipped:

```cpp
// At the end of each write method:
if (!inTransaction_) {
  return save();
}
return Status::ok();
```

This ensures in-transaction changes stay in memory until `COMMIT`.

### 4. Parser changes

Add three new statement types:

```cpp
struct BeginTransactionStatement {};
struct CommitStatement {};
struct RollbackStatement {};
```

Parse `BEGIN`, `COMMIT`, `ROLLBACK` keywords.

### 5. Executor changes

Add three new `executeXxx()` methods that delegate to `Database::begin/commit/rollbackTransaction()`.

### 6. REPL changes

- `Repl` holds transaction state awareness (for error messages).
- No buffering needed — each statement goes through `Executor` which calls `Database` transaction methods directly.
- Add `.help` entry for transaction commands.

### 7. Error handling

- Nested `BEGIN` while already in a transaction: return error "cannot start a transaction while one is already active".
- `COMMIT` / `ROLLBACK` outside a transaction: return error "no active transaction".
- `save()` failure during `COMMIT`: the in-memory changes remain (snapshot is not discarded), allowing a retry or rollback.

## Data Flow

```
BEGIN:
  copy rows_, nextRowId_, catalog_, indexManager_ → transactionState_
  inTransaction_ = true

  write operations:
    modify live state normally (no save() while in transaction)

COMMIT:
  call save() (atomic)
  if save() succeeds:
    clear transactionState_
    inTransaction_ = false
  if save() fails:
    keep transactionState_ (allow retry/rollback)

ROLLBACK:
  rows_ = transactionState_.rows
  nextRowId_ = transactionState_.nextRowId
  catalog_ = transactionState_.catalog
  indexManager_ = transactionState_.indexManager
  clear transactionState_
  inTransaction_ = false
```

## File Changes

| File | Change |
|---|---|
| `include/sqllite/statement.hpp` | Add `BeginTransactionStatement`, `CommitStatement`, `RollbackStatement` to Statement variant |
| `src/parser/parser.cpp` | Parse `BEGIN`, `COMMIT`, `ROLLBACK` |
| `include/sqllite/database.hpp` | Add transaction fields and methods |
| `src/storage/database.cpp` | Implement transaction methods, change `save()` to atomic |
| `include/sqllite/executor.hpp` | Declare new execute methods |
| `src/executor/executor.cpp` | Implement new execute methods |
| `src/cli/repl.cpp` | Update `getStatementType`, add `.help` entries |
| `tests/parser_tests.cpp` | Test parsing of BEGIN/COMMIT/ROLLBACK |
| `tests/executor_tests.cpp` | Test execution of BEGIN/COMMIT/ROLLBACK |
| `tests/storage_tests.cpp` | Test transaction lifecycle, rollback recovery, commit persistence, nested transaction error |
| `tests/test_main.cpp` | Register any new test files |
| `CMakeLists.txt` | Add any new test files |

## Tests

### Parser tests
- `parseBegin` → parses `BEGIN;` to `BeginTransactionStatement`
- `parseCommit` → parses `COMMIT;` to `CommitStatement`
- `parseRollback` → parses `ROLLBACK;` to `RollbackStatement`

### Executor tests
- `executeBeginOutsideTransaction` → success
- `executeCommitOutsideTransaction` → error
- `executeRollbackOutsideTransaction` → error

### Storage tests
- `beginTransactionCreatesSnapshot` → BEGIN sets inTransaction_
- `rollbackRestoresSnapshot` → BEGIN → INSERT → ROLLBACK → old state restored
- `commitPersistsChanges` → BEGIN → INSERT → COMMIT → reopen → data exists
- `nestedBeginFails` → BEGIN → BEGIN → error
- `rollbackAfterMultipleOperations` → BEGIN → multiple INSERTs/DELETEs → ROLLBACK → clean state
- `commitSaveFailurePreservesSnapshot` → (if testable) save failure keeps snapshot
- `rollbackRestoresIndexState` → BEGIN → insert unique key → rollback → index unchanged
- `atomicSavePreventsCorruption` → verify temp file approach works
