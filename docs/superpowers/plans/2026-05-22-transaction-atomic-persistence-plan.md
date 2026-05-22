# Transaction & Atomic Persistence Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add BEGIN/COMMIT/ROLLBACK transaction support and atomic file persistence to sqllite.

**Architecture:** In-memory snapshot on BEGIN. Transaction writes modify live state without calling save(). COMMIT performs atomic save (tmp+fsync+rename), ROLLBACK restores from snapshot.

**Tech Stack:** C++20, std::filesystem, POSIX fsync, CMake build system.

---

## File Map

| File | Responsibility |
|---|---|
| `include/sqllite/btree.hpp` | Add `clone()` declaration to BPlusTree |
| `src/btree.cpp` | Implement `clone()` deep copy with nextLeaf relinking |
| `include/sqllite/index.hpp` | Add `clone()` declaration to IndexManager |
| `src/index.cpp` | Implement IndexManager::clone() delegating to BPlusTree::clone() |
| `include/sqllite/statement.hpp` | Add 3 transaction statement types, update Statement variant |
| `src/parser/parser.cpp` | Add BEGIN/COMMIT/ROLLBACK parsing |
| `include/sqllite/database.hpp` | Add TransactionState struct, inTransaction_, transactionState_ fields, 3 new methods |
| `src/storage/database.cpp` | Implement begin/commit/rollbackTransaction, change save() to atomic, guard write methods with inTransaction_ |
| `include/sqllite/executor.hpp` | Declare 3 new execute methods |
| `src/executor/executor.cpp` | Implement 3 new execute methods |
| `src/cli/repl.cpp` | Add transaction statement types to getStatementType, add .help entries |
| `tests/btree_tests.cpp` | Test BPlusTree::clone() correctness |
| `tests/parser_tests.cpp` | Test parsing BEGIN/COMMIT/ROLLBACK |
| `tests/executor_tests.cpp` | Test execution of BEGIN/COMMIT/ROLLBACK via Executor |
| `tests/storage_tests.cpp` | Test full transaction lifecycle: rollback, commit persistence, nested begin, index state restore |

## Tasks

### Task 1: BPlusTree deep copy (clone)

**Files:**
- Modify: `include/sqllite/btree.hpp:61` — add `clone()` declaration
- Modify: `src/btree.cpp` — add `clone()` implementation at end of file

- [ ] **Step 1: Add clone() declaration**

In `include/sqllite/btree.hpp`, add inside the BPlusTree class before the `private:` line:

```cpp
// Return a deep copy of this tree, including relinked nextLeaf pointers.
[[nodiscard]] BPlusTree clone() const;
```

- [ ] **Step 2: Implement clone()**

In `src/btree.cpp`, add before the final `}` of the namespace. Need helper that clones a node and relinks leaf next pointers. The approach:

1. Collect all leaf nodes from original tree in left-to-right order (traverse)
2. Clone the entire tree structure recursively
3. After cloning, collect all cloned leaves and relink their nextLeaf pointers

```cpp
BPlusTree BPlusTree::clone() const
{
  BPlusTree cloned(order_);
  if (root_ == nullptr) {
    return cloned;
  }

  // Collect original leaves for count verification.
  std::vector<BTreeLeaf*> originalLeaves;
  auto collectLeaves = [&](auto& self, const BTreeNode* node) -> void {
    if (node == nullptr) return;
    if (node->isLeaf()) {
      originalLeaves.push_back(static_cast<BTreeLeaf*>(const_cast<BTreeNode*>(node)));
      return;
    }
    const auto* internal = static_cast<const BTreeInternal*>(node);
    for (const auto& child : internal->children) {
      self(self, child.get());
    }
  };
  collectLeaves(collectLeaves, root_.get());

  // Recursive clone of a single node.
  std::function<BTreeNode*(const BTreeNode*)> cloneNode =
    [&](const BTreeNode* node) -> BTreeNode* {
    if (node == nullptr) return nullptr;
    if (node->isLeaf()) {
      const auto* leaf = static_cast<const BTreeLeaf*>(node);
      auto* clone = new BTreeLeaf();
      clone->keys = leaf->keys;
      clone->rowIds = leaf->rowIds;
      clone->nextLeaf = nullptr; // will be relinked
      return clone;
    }
    const auto* internal = static_cast<const BTreeInternal*>(node);
    auto* clone = new BTreeInternal();
    for (const auto& key : internal->keys) {
      clone->keys.push_back(key);
    }
    for (const auto& child : internal->children) {
      clone->children.push_back(std::unique_ptr<BTreeNode>(cloneNode(child.get())));
    }
    return clone;
  };

  cloned.root_ = std::unique_ptr<BTreeNode>(cloneNode(root_.get()));

  // Collect cloned leaves and relink nextLeaf.
  std::vector<BTreeLeaf*> clonedLeaves;
  auto collectClonedLeaves = [&](auto& self, BTreeNode* node) -> void {
    if (node == nullptr) return;
    if (node->isLeaf()) {
      clonedLeaves.push_back(static_cast<BTreeLeaf*>(node));
      return;
    }
    auto* internal = static_cast<BTreeInternal*>(node);
    for (auto& child : internal->children) {
      self(self, child.get());
    }
  };
  collectClonedLeaves(collectClonedLeaves, cloned.root_.get());

  for (std::size_t i = 0; i + 1 < clonedLeaves.size(); ++i) {
    clonedLeaves[i]->nextLeaf = clonedLeaves[i + 1];
  }

  return cloned;
}
```

- [ ] **Step 3: Add clone test to btree_tests.cpp**

In `tests/btree_tests.cpp`, add before the closing `} // namespace`:

```cpp
void cloneTreeMatchesOriginal()
{
  sqllite::BPlusTree tree(4);
  tree.insert(sqllite::Value(std::int64_t{1}), 10);
  tree.insert(sqllite::Value(std::int64_t{2}), 20);
  tree.insert(sqllite::Value(std::int64_t{3}), 30);

  auto cloned = tree.clone();

  assert(cloned.size() == tree.size());
  assert(cloned.search(sqllite::Value(std::int64_t{1})).value() == 10);
  assert(cloned.search(sqllite::Value(std::int64_t{2})).value() == 20);
  assert(cloned.search(sqllite::Value(std::int64_t{3})).value() == 30);

  // Modifying clone doesn't affect original.
  assert(cloned.remove(sqllite::Value(std::int64_t{2})).isOk());
  assert(cloned.size() == 2);
  assert(tree.size() == 3);
  assert(tree.search(sqllite::Value(std::int64_t{2})).value() == 20);
}

void cloneEmptyTreeIsEmpty()
{
  sqllite::BPlusTree tree(4);
  auto cloned = tree.clone();
  assert(cloned.empty());
}
```

Add calls to `runBTreeTests()` at end of file:

```cpp
void runBTreeTests()
{
  // ... existing calls ...
  cloneTreeMatchesOriginal();
  cloneEmptyTreeIsEmpty();
}
```

- [ ] **Step 4: Build and run btree tests**

```sh
cmake --build build --target sqllite_tests
./build/sqllite_tests
```

Expected: all btree tests pass.

- [ ] **Step 5: Commit**

```sh
git add include/sqllite/btree.hpp src/btree.cpp tests/btree_tests.cpp
git commit -m "feat: add BPlusTree::clone() for deep copy in transaction snapshots"
```

### Task 2: IndexManager deep copy (clone)

**Files:**
- Modify: `include/sqllite/index.hpp:41` — add `clone()` declaration
- Modify: `src/index.cpp` — add `clone()` implementation

- [ ] **Step 1: Add clone() declaration**

In `include/sqllite/index.hpp`, add inside IndexManager before `private:`:

```cpp
// Return a deep copy of this IndexManager including all definitions and trees.
[[nodiscard]] IndexManager clone() const;
```

- [ ] **Step 2: Implement clone()**

In `src/index.cpp`, add before the final `} // namespace sqllite`:

```cpp
IndexManager IndexManager::clone() const
{
  IndexManager cloned;
  cloned.definitions_ = definitions_;
  for (const auto& [name, tree] : trees_) {
    cloned.trees_[name] = tree.clone();
  }
  return cloned;
}
```

- [ ] **Step 3: Add clone test to index_tests.cpp**

In `tests/index_tests.cpp`, add a test that creates an index with entries, clones it, verifies the clone has the same data, then modifies the clone to prove independence. Add before `} // namespace`:

```cpp
void cloneIndexManagerIsIndependent()
{
  sqllite::IndexManager manager;
  assert(manager.createIndex(sqllite::IndexDefinition{"idx1", "users", "id"}).isOk());

  assert(manager.insert("idx1", sqllite::Value(std::int64_t{1}), 10).isOk());
  assert(manager.insert("idx1", sqllite::Value(std::int64_t{2}), 20).isOk());

  auto cloned = manager.clone();

  assert(cloned.hasIndex("idx1"));
  assert(cloned.lookup("idx1", sqllite::Value(std::int64_t{1})).value() == 10);
  assert(cloned.indexNames().size() == manager.indexNames().size());

  // Removing from clone doesn't affect original.
  assert(cloned.remove("idx1", sqllite::Value(std::int64_t{1})).isOk());
  assert(cloned.lookup("idx1", sqllite::Value(std::int64_t{1})).isOk() == false);
  assert(manager.lookup("idx1", sqllite::Value(std::int64_t{1})).value() == 10);
}
```

Add the call to the test runner function at end of file.

- [ ] **Step 4: Build and run index tests**

```sh
cmake --build build --target sqllite_tests
./build/sqllite_tests
```

- [ ] **Step 5: Commit**

```sh
git add include/sqllite/index.hpp src/index.cpp tests/index_tests.cpp
git commit -m "feat: add IndexManager::clone() delegating to BPlusTree::clone()"
```

### Task 3: Transaction statement types and parser

**Files:**
- Modify: `include/sqllite/statement.hpp:68` — add 3 types, update variant
- Modify: `src/parser/parser.cpp:588` — add BEGIN/COMMIT/ROLLBACK parsing in parseTokens

- [ ] **Step 1: Add transaction statement types**

In `include/sqllite/statement.hpp`, add before `struct CreateIndexStatement`:

```cpp
struct BeginTransactionStatement {};
struct CommitStatement {};
struct RollbackStatement {};
```

Update the Statement variant at line 68 to include them:

```cpp
using Statement = std::variant<CreateTableStatement, InsertStatement, SelectStatement, DeleteStatement, CreateIndexStatement, UpdateStatement, BeginTransactionStatement, CommitStatement, RollbackStatement>;
```

- [ ] **Step 2: Add parser dispatch**

In `src/parser/parser.cpp`, add three new parse functions before `parseCreateIndex` (around line 548):

```cpp
[[nodiscard]] Result<Statement> parseBegin(TokenCursor& cursor)
{
  [[maybe_unused]] const auto consumedSemicolon = cursor.match(TokenType::Semicolon);
  if (!cursor.isAtEnd()) {
    return Result<Statement>::failure("unexpected tokens after BEGIN");
  }
  return Result<Statement>::success(BeginTransactionStatement{});
}

[[nodiscard]] Result<Statement> parseCommit(TokenCursor& cursor)
{
  [[maybe_unused]] const auto consumedSemicolon = cursor.match(TokenType::Semicolon);
  if (!cursor.isAtEnd()) {
    return Result<Statement>::failure("unexpected tokens after COMMIT");
  }
  return Result<Statement>::success(CommitStatement{});
}

[[nodiscard]] Result<Statement> parseRollback(TokenCursor& cursor)
{
  [[maybe_unused]] const auto consumedSemicolon = cursor.match(TokenType::Semicolon);
  if (!cursor.isAtEnd()) {
    return Result<Statement>::failure("unexpected tokens after ROLLBACK");
  }
  return Result<Statement>::success(RollbackStatement{});
}
```

In `parseTokens()` (around line 588), add dispatch before the final `return Result<Statement>::failure("unsupported statement");`:

```cpp
if (cursor.matchKeyword("BEGIN")) {
  return parseBegin(cursor);
}

if (cursor.matchKeyword("COMMIT")) {
  return parseCommit(cursor);
}

if (cursor.matchKeyword("ROLLBACK")) {
  return parseRollback(cursor);
}
```

- [ ] **Step 3: Add parser tests**

In `tests/parser_tests.cpp`, add before `} // namespace`:

```cpp
void parsesBeginTransaction()
{
  const sqllite::Parser parser;
  auto result = parser.parseStatement("BEGIN;");
  assert(result.isOk());
  assert(std::holds_alternative<sqllite::BeginTransactionStatement>(result.value()));
}

void parsesCommit()
{
  const sqllite::Parser parser;
  auto result = parser.parseStatement("COMMIT;");
  assert(result.isOk());
  assert(std::holds_alternative<sqllite::CommitStatement>(result.value()));
}

void parsesRollback()
{
  const sqllite::Parser parser;
  auto result = parser.parseStatement("ROLLBACK;");
  assert(result.isOk());
  assert(std::holds_alternative<sqllite::RollbackStatement>(result.value()));
}
```

Add to `runParserTests()`:

```cpp
parsesBeginTransaction();
parsesCommit();
parsesRollback();
```

- [ ] **Step 4: Build and run parser tests**

```sh
cmake --build build --target sqllite_tests
./build/sqllite_tests
```

Expected: all parser tests pass.

- [ ] **Step 5: Commit**

```sh
git add include/sqllite/statement.hpp src/parser/parser.cpp tests/parser_tests.cpp
git commit -m "feat: add BEGIN/COMMIT/ROLLBACK statement types and parsing"
```

### Task 4: Database transaction infrastructure (fields, beginTransaction)

**Files:**
- Modify: `include/sqllite/database.hpp` — add TransactionState, fields, methods
- Modify: `src/storage/database.cpp` — implement beginTransaction

- [ ] **Step 1: Add TransactionState and transaction fields/methods**

In `include/sqllite/database.hpp`, add `TransactionState` struct before the `Database` class:

```cpp
struct TransactionState {
  std::map<std::string, std::map<RowId, Row>> rows;
  std::map<std::string, RowId> nextRowId;
  Catalog catalog;
  IndexManager indexManager;
};
```

Inside the `Database` class, add before the `private:` line:

```cpp
[[nodiscard]] Status beginTransaction();
[[nodiscard]] Status commitTransaction();
[[nodiscard]] Status rollbackTransaction();
```

Inside the `private:` section, add after `IndexManager indexManager_;`:

```cpp
bool inTransaction_ = false;
std::optional<TransactionState> transactionState_;
```

Add `#include <optional>` at the top of the file if not already present (it is not — add it).

- [ ] **Step 2: Implement beginTransaction()**

In `src/storage/database.cpp`, add before `Result<Database> Database::open`:

```cpp
Status Database::beginTransaction()
{
  if (inTransaction_) {
    return Status::error("cannot start a transaction while one is already active");
  }

  transactionState_ = TransactionState{
    rows_,
    nextRowId_,
    catalog_.clone(),
    indexManager_.clone()
  };
  inTransaction_ = true;
  return Status::ok();
}
```

Wait — `Catalog` doesn't have a `clone()` method yet. Since `Catalog` only holds `std::map<std::string, TableDefinition>` and all its members are copyable types (strings, enums, vectors), the default copy constructor works. We can just do `catalog_` directly. But we need to make `TransactionState` constructible with a copied `Catalog`. Since `Catalog` is copyable by default (its only member is `std::map` which is copyable), we can just assign:

```cpp
Status Database::beginTransaction()
{
  if (inTransaction_) {
    return Status::error("cannot start a transaction while one is already active");
  }

  TransactionState snapshot;
  snapshot.rows = rows_;
  snapshot.nextRowId = nextRowId_;
  snapshot.indexManager = indexManager_.clone();
  // Catalog is copyable via default copy constructor.
  // We need to expose a copy method or make catalog_ accessible.
  // Since catalog_ is private and there's no copy method, add one.

  inTransaction_ = true;
  transactionState_ = std::move(snapshot);
  return Status::ok();
}
```

Actually, we need access to `catalog_` from within `Database::beginTransaction()` since it's a member function — yes, we have direct access. We just need to copy it into the snapshot. Let me reconsider the TransactionState struct. Since `TransactionState` holds a `Catalog` by value and `Catalog` is copyable, we can do:

```cpp
TransactionState snapshot;
snapshot.rows = rows_;
snapshot.nextRowId = nextRowId_;
snapshot.catalog = catalog_; // uses Catalog's default copy
snapshot.indexManager = indexManager_.clone();
```

But TransactionState's `catalog` member is of type `Catalog` — yes, `#include "sqllite/catalog.hpp"` is already in database.hpp. Good.

- [ ] **Step 3: Guard all write methods with inTransaction_ check**

In `src/storage/database.cpp`, modify the end of each write method to conditionally call `save()`:

In `createTable` (line 76): replace `return save();` with:
```cpp
if (inTransaction_) {
  return Status::ok();
}
return save();
```

In `insert` (line 144): replace `return save();` with:
```cpp
if (inTransaction_) {
  return Status::ok();
}
return save();
```

In `createIndex` (line 244): replace `return save();` with:
```cpp
if (inTransaction_) {
  return Status::ok();
}
return save();
```

In `deleteRows` (line 358): replace `auto saveStatus = save();` with:
```cpp
Status saveStatus = Status::ok();
if (!inTransaction_) {
  saveStatus = save();
}
```

In `updateRows` (line 578): replace `auto saveStatus = save();` with:
```cpp
Status saveStatus = Status::ok();
if (!inTransaction_) {
  saveStatus = save();
}
```

- [ ] **Step 4: Build only (no tests yet for begin)**

```sh
cmake --build build --target sqllite_tests
```

Expected: compiles without errors.

- [ ] **Step 5: Add storage test for beginTransaction**

In `tests/storage_tests.cpp`, add before `} // namespace`:

```cpp
void beginTransactionSetsInTransaction()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::TableDefinition table{
    "users",
    { {
      { "id", sqllite::DataType::Integer },
    } }
  };
  assert(database.value().createTable(std::move(table)).isOk());

  auto status = database.value().beginTransaction();
  assert(status.isOk());

  std::filesystem::remove(path);
}

void nestedBeginFails()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::TableDefinition table{
    "users",
    { {
      { "id", sqllite::DataType::Integer },
    } }
  };
  assert(database.value().createTable(std::move(table)).isOk());
  assert(database.value().beginTransaction().isOk());

  auto status = database.value().beginTransaction();
  assert(!status.isOk());

  std::filesystem::remove(path);
}
```

Add to `runStorageTests()`:

```cpp
beginTransactionSetsInTransaction();
nestedBeginFails();
```

- [ ] **Step 6: Build and run storage tests**

```sh
cmake --build build --target sqllite_tests
./build/sqllite_tests
```

- [ ] **Step 7: Commit**

```sh
git add include/sqllite/database.hpp src/storage/database.cpp tests/storage_tests.cpp
git commit -m "feat: add beginTransaction with in-memory snapshot and conditional save"
```

### Task 5: commitTransaction and rollbackTransaction

**Files:**
- Modify: `include/sqllite/database.hpp` — already declared in Task 4
- Modify: `src/storage/database.cpp` — implement commit and rollback

- [ ] **Step 1: Implement commitTransaction()**

In `src/storage/database.cpp`, after `beginTransaction()`:

```cpp
Status Database::commitTransaction()
{
  if (!inTransaction_) {
    return Status::error("no active transaction");
  }

  const auto saveStatus = save();
  if (saveStatus.isOk()) {
    transactionState_.reset();
    inTransaction_ = false;
  }
  // If save fails, keep the snapshot so caller can retry or rollback.
  return saveStatus;
}
```

- [ ] **Step 2: Implement rollbackTransaction()**

```cpp
Status Database::rollbackTransaction()
{
  if (!inTransaction_) {
    return Status::error("no active transaction");
  }

  rows_ = std::move(transactionState_->rows);
  nextRowId_ = std::move(transactionState_->nextRowId);
  catalog_ = std::move(transactionState_->catalog);
  indexManager_ = std::move(transactionState_->indexManager);
  transactionState_.reset();
  inTransaction_ = false;
  return Status::ok();
}
```

- [ ] **Step 3: Add rollback and commit storage tests**

In `tests/storage_tests.cpp`, add before `} // namespace`:

```cpp
void rollbackRestoresSnapshot()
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

  assert(database.value().beginTransaction().isOk());
  assert(database.value().insert("users", { { std::int64_t{2}, std::string("bob") } }).isOk());
  assert(database.value().insert("users", { { std::int64_t{3}, std::string("charlie") } }).isOk());

  auto status = database.value().rollbackTransaction();
  assert(status.isOk());

  auto rows = database.value().selectAll("users");
  assert(rows.isOk());
  assert(rows.value().size() == 1);
  assert(std::get<std::string>(rows.value()[0].values[1]) == "alice");
  assert(database.value().tableNames().size() == 1);

  std::filesystem::remove(path);
}

void commitPersistsChanges()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  {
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

    assert(database.value().beginTransaction().isOk());
    assert(database.value().insert("users", { { std::int64_t{1}, std::string("alice") } }).isOk());
    assert(database.value().insert("users", { { std::int64_t{2}, std::string("bob") } }).isOk());

    assert(database.value().commitTransaction().isOk());
  }

  {
    auto database = sqllite::Database::open(path);
    assert(database.isOk());

    auto rows = database.value().selectAll("users");
    assert(rows.isOk());
    assert(rows.value().size() == 2);
  }

  std::filesystem::remove(path);
}

void commitOutsideTransactionFails()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  auto status = database.value().commitTransaction();
  assert(!status.isOk());

  std::filesystem::remove(path);
}

void rollbackOutsideTransactionFails()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  auto status = database.value().rollbackTransaction();
  assert(!status.isOk());

  std::filesystem::remove(path);
}

void rollbackRestoresIndexState()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::TableDefinition table{
    "users",
    { {
      { "id", sqllite::DataType::Integer },
    } }
  };
  assert(database.value().createTable(table).isOk());
  assert(database.value().createIndex(
    sqllite::IndexDefinition{"idx_users_id", "users", "id"},
    table
  ).isOk());
  assert(database.value().insert("users", { { std::int64_t{1} } }).isOk());

  assert(database.value().beginTransaction().isOk());
  // Insert should fail during transaction too because index still rejects dupes.
  assert(!database.value().insert("users", { { std::int64_t{1} } }).isOk());

  assert(database.value().rollbackTransaction().isOk());

  // After rollback, index state should be unchanged.
  auto rows = database.value().selectAll("users");
  assert(rows.isOk());
  assert(rows.value().size() == 1);

  std::filesystem::remove(path);
}

void rollbackAfterDeleteRestoresDeletedRows()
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

  assert(database.value().beginTransaction().isOk());
  auto deleteResult = database.value().deleteRows(
    "users",
    sqllite::WhereCondition{"id", sqllite::ComparisonOperator::Equal, std::int64_t{1}}
  );
  assert(deleteResult.isOk());
  assert(deleteResult.value() == 1);

  assert(database.value().rollbackTransaction().isOk());

  auto rows = database.value().selectAll("users");
  assert(rows.isOk());
  assert(rows.value().size() == 2);

  std::filesystem::remove(path);
}
```

Add all to `runStorageTests()`:

```cpp
rollbackRestoresSnapshot();
commitPersistsChanges();
commitOutsideTransactionFails();
rollbackOutsideTransactionFails();
rollbackRestoresIndexState();
rollbackAfterDeleteRestoresDeletedRows();
```

- [ ] **Step 4: Build and run storage tests**

```sh
cmake --build build --target sqllite_tests
./build/sqllite_tests
```

- [ ] **Step 5: Commit**

```sh
git add src/storage/database.cpp tests/storage_tests.cpp
git commit -m "feat: implement commitTransaction and rollbackTransaction"
```

### Task 6: Atomic save()

**Files:**
- Modify: `src/storage/database.cpp:758` — replace save() implementation

- [ ] **Step 1: Replace save() with atomic version**

In `src/storage/database.cpp`, replace the `save()` method body. Instead of opening the db file directly with `std::ios::trunc`, write to a `.tmp` file, flush, fsync, rename:

```cpp
Status Database::save() const
{
  SQLLITE_LOG_DEBUG("Database::save: path={}", path_.string());

  const auto tmpPath = std::filesystem::path(path_.string() + ".tmp");

  std::ofstream output(tmpPath, std::ios::trunc);
  if (!output.is_open()) {
    return Status::error("failed to write database file");
  }

  output << kHeader << '\n';

  for (const auto& tableName : catalog_.tableNames()) {
    auto table = tableDefinition(tableName);
    if (!table.isOk()) {
      return Status::error(table.error());
    }

    output << kTablePrefix << table.value().name << '\n';
    for (const auto& column : table.value().schema.columns) {
      output << kColumnPrefix << column.name << ' ' << toString(column.type) << '\n';
    }

    auto indexes = indexManager_.indexesForTable(tableName);
    for (const auto& index : indexes) {
      output << kIndexPrefix << index.name << " ON " << index.columnName << " UNIQUE" << '\n';
    }

    output << kDataMarker << '\n';

    const auto rowIter = rows_.find(tableName);
    if (rowIter != rows_.end()) {
      for (const auto& [rowId, row] : rowIter->second) {
        output << kRowPrefix << storage::serializeRow(rowId, row) << '\n';
      }

      for (const auto& index : indexes) {
        const auto* tree = indexManager_.getTree(index.name);
        if (tree != nullptr) {
          output << kIndexDataMarker << index.name << '\n';
          output << tree->serialize() << '\n';
          output << kEndIndexMarker << '\n';
        }
      }
    }

    output << kEndTableMarker << '\n';
  }

  output.flush();
  if (!output.good()) {
    return Status::error("failed to flush database file");
  }

  const int fd = fileno(output.native_handle());
  if (fd < 0 || ::fsync(fd) != 0) {
    return Status::error("failed to fsync database file");
  }

  output.close();

  std::error_code ec;
  std::filesystem::rename(tmpPath, path_, ec);
  if (ec) {
    return Status::error("failed to atomically replace database file: " + ec.message());
  }

  // fsync parent directory
  const auto dirFd = ::open(path_.parent_path().c_str(), O_RDONLY);
  if (dirFd >= 0) {
    ::fsync(dirFd);
    ::close(dirFd);
  }

  return Status::ok();
}
```

Add `#include <fcntl.h>` and `#include <unistd.h>` at the top of `database.cpp` for `fileno`, `fsync`, `open`, `close`.

- [ ] **Step 2: Build and run all storage tests**

```sh
cmake --build build --target sqllite_tests
./build/sqllite_tests
```

Expected: all storage tests pass. The atomic save shouldn't change behavior for passing tests — it's a correctness preservation change.

- [ ] **Step 3: Commit**

```sh
git add src/storage/database.cpp
git commit -m "feat: make save() atomic using temp file + fsync + rename"
```

### Task 7: Executor transaction methods

**Files:**
- Modify: `include/sqllite/executor.hpp` — add 3 new method declarations
- Modify: `src/executor/executor.cpp` — add 3 new execute methods

- [ ] **Step 1: Add method declarations**

In `include/sqllite/executor.hpp`, add before the closing `}` of the class:

```cpp
[[nodiscard]] ExecutionResult executeBeginTransaction(const BeginTransactionStatement& statement);
[[nodiscard]] ExecutionResult executeCommit(const CommitStatement& statement);
[[nodiscard]] ExecutionResult executeRollback(const RollbackStatement& statement);
```

- [ ] **Step 2: Add executor implementations**

In `src/executor/executor.cpp`, add before `} // namespace sqllite`:

```cpp
ExecutionResult Executor::executeBeginTransaction(const BeginTransactionStatement&)
{
  SQLLITE_LOG_DEBUG("executing BeginTransaction");
  const auto status = database_.beginTransaction();
  if (!status.isOk()) {
    SQLLITE_LOG_WARN("BeginTransaction failed: {}", status.message());
    return fail(status.message());
  }
  return ok("transaction started");
}

ExecutionResult Executor::executeCommit(const CommitStatement&)
{
  SQLLITE_LOG_DEBUG("executing Commit");
  const auto status = database_.commitTransaction();
  if (!status.isOk()) {
    SQLLITE_LOG_WARN("Commit failed: {}", status.message());
    return fail(status.message());
  }
  return ok("transaction committed");
}

ExecutionResult Executor::executeRollback(const RollbackStatement&)
{
  SQLLITE_LOG_DEBUG("executing Rollback");
  const auto status = database_.rollbackTransaction();
  if (!status.isOk()) {
    SQLLITE_LOG_WARN("Rollback failed: {}", status.message());
    return fail(status.message());
  }
  return ok("transaction rolled back");
}
```

- [ ] **Step 3: Wire up in execute() dispatch**

In `src/executor/executor.cpp`, inside the `execute()` method's `std::visit`, add three new `if constexpr` branches before the final `}`:

```cpp
else if constexpr (std::is_same_v<StatementType, BeginTransactionStatement>) {
  return executeBeginTransaction(typedStatement);
} else if constexpr (std::is_same_v<StatementType, CommitStatement>) {
  return executeCommit(typedStatement);
} else if constexpr (std::is_same_v<StatementType, RollbackStatement>) {
  return executeRollback(typedStatement);
}
```

- [ ] **Step 4: Add executor tests**

In `tests/executor_tests.cpp`, add before `} // namespace`:

```cpp
void executeBeginTransactionSucceeds()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "CREATE TABLE users (id INT, name TEXT);");

  auto statement = parser.parseStatement("BEGIN;");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(result.success);

  std::filesystem::remove(path);
}

void executeCommitOutsideTransactionFails()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());

  auto statement = parser.parseStatement("COMMIT;");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(!result.success);

  std::filesystem::remove(path);
}

void executeRollbackOutsideTransactionFails()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());

  auto statement = parser.parseStatement("ROLLBACK;");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(!result.success);

  std::filesystem::remove(path);
}

void executeTransactionRollbackViaExecutor()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "CREATE TABLE users (id INT, name TEXT);");
  executeSql(parser, executor, "INSERT INTO users VALUES (1, 'alice');");

  executeSql(parser, executor, "BEGIN;");
  executeSql(parser, executor, "INSERT INTO users VALUES (2, 'bob');");

  auto rollbackStmt = parser.parseStatement("ROLLBACK;");
  assert(rollbackStmt.isOk());
  const auto rollbackResult = executor.execute(rollbackStmt.value());
  assert(rollbackResult.success);

  auto selectStmt = parser.parseStatement("SELECT * FROM users;");
  assert(selectStmt.isOk());
  const auto selectResult = executor.execute(selectStmt.value());
  assert(selectResult.success);
  assert(selectResult.rows.size() == 1);

  std::filesystem::remove(path);
}

void executeTransactionCommitViaExecutorPersists()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  {
    auto database = sqllite::Database::open(path);
    assert(database.isOk());

    sqllite::Parser parser;
    sqllite::Executor executor(database.value());
    executeSql(parser, executor, "CREATE TABLE users (id INT, name TEXT);");

    executeSql(parser, executor, "BEGIN;");
    executeSql(parser, executor, "INSERT INTO users VALUES (1, 'alice');");

    auto commitStmt = parser.parseStatement("COMMIT;");
    assert(commitStmt.isOk());
    const auto commitResult = executor.execute(commitStmt.value());
    assert(commitResult.success);
  }

  {
    auto database = sqllite::Database::open(path);
    assert(database.isOk());

    auto rows = database.value().selectAll("users");
    assert(rows.isOk());
    assert(rows.value().size() == 1);
  }

  std::filesystem::remove(path);
}

void executeNestedBeginFailsViaExecutor()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "BEGIN;");

  auto nestedStmt = parser.parseStatement("BEGIN;");
  assert(nestedStmt.isOk());
  const auto result = executor.execute(nestedStmt.value());
  assert(!result.success);

  std::filesystem::remove(path);
}
```

Add all to `runExecutorTests()`:

```cpp
executeBeginTransactionSucceeds();
executeCommitOutsideTransactionFails();
executeRollbackOutsideTransactionFails();
executeTransactionRollbackViaExecutor();
executeTransactionCommitViaExecutorPersists();
executeNestedBeginFailsViaExecutor();
```

- [ ] **Step 5: Build and run all tests**

```sh
cmake --build build --target sqllite_tests
./build/sqllite_tests
```

- [ ] **Step 6: Commit**

```sh
git add include/sqllite/executor.hpp src/executor/executor.cpp tests/executor_tests.cpp
git commit -m "feat: add executor dispatch for BEGIN/COMMIT/ROLLBACK"
```

### Task 8: REPL transaction awareness

**Files:**
- Modify: `src/cli/repl.cpp` — update getStatementType, add .help entries

- [ ] **Step 1: Update getStatementType**

In `src/cli/repl.cpp`, inside `getStatementType()`, add before the `return "Unknown";` line:

```cpp
if constexpr (std::is_same_v<T, BeginTransactionStatement>) return "BeginTransaction";
if constexpr (std::is_same_v<T, CommitStatement>) return "Commit";
if constexpr (std::is_same_v<T, RollbackStatement>) return "Rollback";
```

- [ ] **Step 2: Add .help entries**

In `src/cli/repl.cpp`, inside the `.help` handler, add to the output:

```cpp
output_ << "  BEGIN;\n";
output_ << "  COMMIT;\n";
output_ << "  ROLLBACK;\n";
```

- [ ] **Step 3: Build and test REPL manually**

```sh
cmake --build build
echo -e "CREATE TABLE t (id INT);\nBEGIN;\nINSERT INTO t VALUES (1);\nROLLBACK;\nSELECT * FROM t;\n.exit" | ./build/sqllite /tmp/test_manual.db
```

Expected: SELECT returns 0 rows after rollback. Clean up:

```sh
rm -f /tmp/test_manual.db
```

- [ ] **Step 4: Commit**

```sh
git add src/cli/repl.cpp
git commit -m "feat: add transaction statement type labels and help entries to REPL"
```

### Task 9: Full test run and final verification

- [ ] **Step 1: Run all tests**

```sh
ctest --test-dir build
```

Expected: all tests pass.

- [ ] **Step 2: Final commit message if anything changed**

If no changes needed, skip. Otherwise commit with appropriate message.

---

## Self-Review Checklist

1. **Spec coverage:** All spec requirements covered — statement types, parser, executor, Database methods, atomic save, conditional save, REPL, tests for all layers.
2. **Placeholder scan:** No TBD/TODO. All code blocks contain actual implementation. All test code is complete.
3. **Type consistency:** `Status`, `Result<T>`, `ExecutionResult` patterns match existing code. Statement types follow existing naming. Method names match spec exactly.
4. **Ordering:** Tasks are ordered by dependency — BPlusTree clone → IndexManager clone → statements/parser → database infrastructure → commit/rollback → atomic save → executor → REPL → final verification.
