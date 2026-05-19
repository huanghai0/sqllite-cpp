# B+Tree 唯一索引 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 实现 B+Tree 唯一索引系统，支持 CREATE UNIQUE INDEX、插入唯一性校验、WHERE 等值查询命中索引。

**Architecture:** 新增 BPlusTree 数据结构 + IndexManager 管理层，集成到现有 Database 中。Database 的存储从 `vector<Row>` 改为 `map<rowid, Row>`。Executor 检测索引自动走索引查询。Parser 新增 CREATE UNIQUE INDEX 语法解析。

**Tech Stack:** C++20, CMake, 自定义测试 harness

---

## File Map

| Action | File | Responsibility |
|---|---|---|
| Modify | `include/sqllite/types.hpp` | Add `RowId` alias, extract `compareValues()` |
| Modify | `src/executor/executor.cpp` | Remove `compareValues()`, use from types.hpp |
| Modify | `src/types.cpp` | Add `compareValues()` implementation |
| Create | `include/sqllite/btree.hpp` | B+Tree public API |
| Create | `src/btree.cpp` | B+Tree implementation (nodes, insert, search, serialize) |
| Create | `tests/btree_tests.cpp` | B+Tree unit tests |
| Create | `include/sqllite/index.hpp` | IndexManager public API |
| Create | `src/index.cpp` | IndexManager implementation |
| Create | `tests/index_tests.cpp` | IndexManager unit tests |
| Modify | `include/sqllite/database.hpp` | Add rowid storage, IndexManager, new methods |
| Modify | `src/storage/database.cpp` | Rowid integration, index serialization, index methods |
| Modify | `include/sqllite/statement.hpp` | Add `CreateIndexStatement` |
| Modify | `src/executor/executor.cpp` | Index-aware SELECT/INSERT |
| Modify | `include/sqllite/parser.hpp` | No changes needed (already returns Statement variant) |
| Modify | `src/parser/parser.cpp` | Parse CREATE UNIQUE INDEX |
| Modify | `include/sqllite/repl.hpp` | No changes needed |
| Modify | `src/cli/repl.cpp` | Add `.indexes` meta command |
| Modify | `CMakeLists.txt` | Add new source/test files |
| Modify | `tests/test_main.cpp` | Add new test dispatchers |
| Modify | `tests/storage_tests.cpp` | Update for rowid-based storage |
| Modify | `tests/executor_tests.cpp` | Update for rowid-based storage |
| Modify | `docs/file-format.md` | Document INDEX blocks |

---

### Task 1: 基础设施 — compareValues 提取 + RowId 类型

**Files:**
- Modify: `include/sqllite/types.hpp`
- Modify: `src/types.cpp`
- Modify: `src/executor/executor.cpp`

- [ ] **Step 1: Add RowId alias and compareValues declaration to types.hpp**

Add to `include/sqllite/types.hpp` (after `Row` struct, before `TableDefinition`):

```cpp
// Unique row identifier, auto-assigned on insert.
using RowId = uint64_t;

/**
 * Returns -1 if left < right, 0 if left == right, 1 if left > right.
 * Assumes both values have compatible types (same variant index).
 */
[[nodiscard]] int compareValues(const Value& left, const Value& right);
```

- [ ] **Step 2: Add compareValues implementation to types.cpp**

Read `src/types.cpp` first, then add at the end of the file (before the closing namespace brace):

```cpp
int compareValues(const Value& left, const Value& right)
{
  if (std::holds_alternative<std::int64_t>(left)) {
    const auto lhs = std::get<std::int64_t>(left);
    const auto rhs = std::get<std::int64_t>(right);
    return (lhs > rhs) - (lhs < rhs);
  }

  if (std::holds_alternative<DateValue>(left)) {
    const auto& lhs = std::get<DateValue>(left).text;
    const auto& rhs = std::get<DateValue>(right).text;
    return (lhs > rhs) - (lhs < rhs);
  }

  const auto& lhs = std::get<std::string>(left);
  const auto& rhs = std::get<std::string>(right);
  return (lhs > rhs) - (lhs < rhs);
}
```

- [ ] **Step 3: Remove compareValues from executor.cpp, add types.hpp include**

In `src/executor/executor.cpp`:
1. Delete the `compareValues` function (lines 67-84)
2. Add `#include "sqllite/types.hpp"` at the top if not already present (it already is)
3. The anonymous-namespace calls to `compareValues` at line 179 will now resolve to the declaration in `types.hpp` and link to the implementation in `types.cpp`

- [ ] **Step 4: Build and verify compilation**

Run: `cmake --build build`
Expected: All targets compile successfully with no errors.

- [ ] **Step 5: Run existing tests to verify no regression**

Run: `ctest --test-dir build`
Expected: All existing tests pass (same as before).

---

### Task 2: B+Tree 核心实现

**Files:**
- Create: `include/sqllite/btree.hpp`
- Create: `src/btree.cpp`
- Create: `tests/btree_tests.cpp`
- Modify: `tests/test_main.cpp`
- Modify: `CMakeLists.txt`

- [ ] **Step 1: Write B+Tree header**

Create `include/sqllite/btree.hpp`:

```cpp
#pragma once

#include "sqllite/types.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace sqllite {

// Forward declarations.
struct BTreeLeaf;
struct BTreeInternal;

// Abstract base for B+Tree nodes.
struct BTreeNode {
  virtual ~BTreeNode() = default;
  [[nodiscard]] virtual bool isLeaf() const = 0;
};

struct BTreeLeaf : BTreeNode {
  [[nodiscard]] bool isLeaf() const override { return true; }

  std::vector<Value> keys;
  std::vector<RowId> rowIds;
  BTreeLeaf* nextLeaf = nullptr;
};

struct BTreeInternal : BTreeNode {
  [[nodiscard]] bool isLeaf() const override { return false; }

  std::vector<Value> keys;
  std::vector<std::unique_ptr<BTreeNode>> children;
};

class BPlusTree {
public:
  // Maximum number of children per internal node (max keys = order - 1).
  static constexpr uint32_t kDefaultOrder = 4;

  explicit BPlusTree(uint32_t order = kDefaultOrder);

  // Insert a key-rowId pair. Returns error if key already exists.
  [[nodiscard]] Status insert(Value key, RowId rowId);

  // Search for a key, returns the associated rowId.
  [[nodiscard]] Result<RowId> search(const Value& key) const;

  // Check if a key exists in the tree.
  [[nodiscard]] bool contains(const Value& key) const;

  // Return true if the tree is empty.
  [[nodiscard]] bool empty() const;

  // Serialize all leaf entries as sorted text lines: "key_encoding\tr:rowId\n"
  // Key encoding reuses serializeValue from storage::serializer.
  // Returns plain text suitable for file storage.
  [[nodiscard]] std::string serialize() const;

  // Rebuild the tree from serialized text (sorted key-rowId lines).
  // Each line: "key_encoding\tr:rowId"
  [[nodiscard]] Status deserialize(const std::string& text);

  // Return total number of entries across all leaves.
  [[nodiscard]] std::size_t size() const;

private:
  uint32_t order_;
  std::unique_ptr<BTreeNode> root_;

  // Helper to ensure root exists.
  void ensureRoot();
};

} // namespace sqllite
```

- [ ] **Step 2: Write B+Tree implementation**

Create `src/btree.cpp`:

```cpp
#include "sqllite/btree.hpp"

#include "storage/serializer.hpp"

#include <charconv>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace sqllite {
namespace {

struct SplitResult {
  Value promotedKey;
  std::unique_ptr<BTreeNode> newRight;
};

enum class InsertStatus {
  Ok,
  Duplicate,
  Split
};

struct InsertOutcome {
  InsertStatus status;
  std::optional<SplitResult> split;
};

[[nodiscard]] InsertOutcome insertIntoNode(BTreeNode* node, Value key, RowId rowId, uint32_t order)
{
  if (node->isLeaf()) {
    auto* leaf = static_cast<BTreeLeaf*>(node);

    for (std::size_t i = 0; i < leaf->keys.size(); ++i) {
      if (compareValues(key, leaf->keys[i]) == 0) {
        return { InsertStatus::Duplicate, std::nullopt };
      }
    }

    std::size_t pos = 0;
    while (pos < leaf->keys.size() && compareValues(key, leaf->keys[pos]) > 0) {
      ++pos;
    }

    leaf->keys.insert(leaf->keys.begin() + static_cast<long>(pos), std::move(key));
    leaf->rowIds.insert(leaf->rowIds.begin() + static_cast<long>(pos), rowId);

    if (leaf->keys.size() >= order) {
      auto newLeaf = std::make_unique<BTreeLeaf>();
      std::size_t mid = leaf->keys.size() / 2;

      newLeaf->keys.assign(leaf->keys.begin() + static_cast<long>(mid), leaf->keys.end());
      newLeaf->rowIds.assign(leaf->rowIds.begin() + static_cast<long>(mid), leaf->rowIds.end());

      leaf->keys.erase(leaf->keys.begin() + static_cast<long>(mid), leaf->keys.end());
      leaf->rowIds.erase(leaf->rowIds.begin() + static_cast<long>(mid), leaf->rowIds.end());

      newLeaf->nextLeaf = leaf->nextLeaf;
      leaf->nextLeaf = newLeaf.get();

      return { InsertStatus::Split, SplitResult { newLeaf->keys.front(), std::move(newLeaf) } };
    }

    return { InsertStatus::Ok, std::nullopt };
  }

  auto* internal = static_cast<BTreeInternal*>(node);

  std::size_t i = 0;
  while (i < internal->keys.size() && compareValues(key, internal->keys[i]) >= 0) {
    ++i;
  }

  auto result = insertIntoNode(internal->children[i].get(), std::move(key), rowId, order);
  if (result.status != InsertStatus::Ok) {
    return result;
  }

  if (!result.split.has_value()) {
    return { InsertStatus::Ok, std::nullopt };
  }

  internal->keys.insert(internal->keys.begin() + static_cast<long>(i), std::move(result.split->promotedKey));
  internal->children.insert(internal->children.begin() + static_cast<long>(i + 1), std::move(result.split->newRight));

  if (internal->keys.size() >= order) {
    auto newInternal = std::make_unique<BTreeInternal>();
    std::size_t mid = internal->keys.size() / 2;

    Value promotedKey = std::move(internal->keys[mid]);

    newInternal->keys.assign(
      internal->keys.begin() + static_cast<long>(mid + 1),
      internal->keys.end()
    );
    newInternal->children.assign(
      internal->children.begin() + static_cast<long>(mid + 1),
      internal->children.end()
    );

    internal->keys.erase(internal->keys.begin() + static_cast<long>(mid), internal->keys.end());
    internal->children.erase(internal->children.begin() + static_cast<long>(mid + 1), internal->children.end());

    return { InsertStatus::Split, SplitResult { std::move(promotedKey), std::move(newInternal) } };
  }

  return { InsertStatus::Ok, std::nullopt };
}

void collectLeafEntries(const BTreeNode* node, std::vector<std::pair<Value, RowId>>& entries)
{
  if (!node) return;
  if (node->isLeaf()) {
    const auto* leaf = static_cast<const BTreeLeaf*>(node);
    for (std::size_t i = 0; i < leaf->keys.size(); ++i) {
      entries.emplace_back(leaf->keys[i], leaf->rowIds[i]);
    }
  } else {
    const auto* internal = static_cast<const BTreeInternal*>(node);
    for (const auto& child : internal->children) {
      collectLeafEntries(child.get(), entries);
    }
  }
}

[[nodiscard]] Value deserializeKey(const std::string& text)
{
  auto result = storage::deserializeValue(text);
  if (!result.isOk()) {
    throw std::logic_error("failed to deserialize B+Tree key: " + result.error());
  }
  return result.value();
}

[[nodiscard]] RowId parseRowId(const std::string& text)
{
  if (text.size() < 2 || text[0] != 'r' || text[1] != ':') {
    throw std::logic_error("invalid rowId encoding: " + text);
  }

  uint64_t rowId = 0;
  const auto* begin = text.data() + 2;
  const auto* end = text.data() + text.size();
  auto res = std::from_chars(begin, end, rowId);
  if (res.ec != std::errc{} || res.ptr != end) {
    throw std::logic_error("invalid rowId value: " + text);
  }
  return rowId;
}

} // namespace

BPlusTree::BPlusTree(uint32_t order)
  : order_(order)
  , root_(nullptr)
{
}

void BPlusTree::ensureRoot()
{
  if (!root_) {
    root_ = std::make_unique<BTreeLeaf>();
  }
}

bool BPlusTree::empty() const
{
  return !root_;
}

std::size_t BPlusTree::size() const
{
  std::vector<std::pair<Value, RowId>> entries;
  collectLeafEntries(root_.get(), entries);
  return entries.size();
}

Result<RowId> BPlusTree::search(const Value& key) const
{
  if (!root_) {
    return Result<RowId>::failure("tree is empty");
  }

  const BTreeNode* node = root_.get();
  while (!node->isLeaf()) {
    const auto* internal = static_cast<const BTreeInternal*>(node);
    std::size_t i = 0;
    while (i < internal->keys.size() && compareValues(key, internal->keys[i]) >= 0) {
      ++i;
    }
    node = internal->children[i].get();
  }

  const auto* leaf = static_cast<const BTreeLeaf*>(node);
  for (std::size_t i = 0; i < leaf->keys.size(); ++i) {
    if (compareValues(key, leaf->keys[i]) == 0) {
      return Result<RowId>::success(leaf->rowIds[i]);
    }
  }

  return Result<RowId>::failure("key not found");
}

bool BPlusTree::contains(const Value& key) const
{
  auto result = search(key);
  return result.isOk();
}

Status BPlusTree::insert(Value key, RowId rowId)
{
  ensureRoot();

  if (root_->isLeaf()) {
    auto* leaf = static_cast<BTreeLeaf*>(root_.get());

    for (std::size_t i = 0; i < leaf->keys.size(); ++i) {
      if (compareValues(key, leaf->keys[i]) == 0) {
        return Status::error("duplicate key in B+Tree insert");
      }
    }

    std::size_t pos = 0;
    while (pos < leaf->keys.size() && compareValues(key, leaf->keys[pos]) > 0) {
      ++pos;
    }

    leaf->keys.insert(leaf->keys.begin() + static_cast<long>(pos), std::move(key));
    leaf->rowIds.insert(leaf->rowIds.begin() + static_cast<long>(pos), rowId);

    if (leaf->keys.size() >= order_) {
      auto newLeaf = std::make_unique<BTreeLeaf>();
      std::size_t mid = leaf->keys.size() / 2;

      newLeaf->keys.assign(leaf->keys.begin() + static_cast<long>(mid), leaf->keys.end());
      newLeaf->rowIds.assign(leaf->rowIds.begin() + static_cast<long>(mid), leaf->rowIds.end());

      leaf->keys.erase(leaf->keys.begin() + static_cast<long>(mid), leaf->keys.end());
      leaf->rowIds.erase(leaf->rowIds.begin() + static_cast<long>(mid), leaf->rowIds.end());

      newLeaf->nextLeaf = leaf->nextLeaf;
      leaf->nextLeaf = newLeaf.get();

      auto newRoot = std::make_unique<BTreeInternal>();
      newRoot->keys.push_back(newLeaf->keys.front());
      newRoot->children.push_back(std::move(root_));
      newRoot->children.push_back(std::move(newLeaf));

      root_ = std::move(newRoot);
    }

    return Status::ok();
  }

  auto result = insertIntoNode(root_.get(), std::move(key), rowId, order_);
  if (result.status == InsertStatus::Duplicate) {
    return Status::error("duplicate key in B+Tree insert");
  }

  if (result.status == InsertStatus::Split && result.split.has_value()) {
    auto newRoot = std::make_unique<BTreeInternal>();
    newRoot->keys.push_back(std::move(result.split->promotedKey));
    newRoot->children.push_back(std::move(root_));
    newRoot->children.push_back(std::move(result.split->newRight));
    root_ = std::move(newRoot);
  }

  return Status::ok();
}

std::string BPlusTree::serialize() const
{
  std::vector<std::pair<Value, RowId>> entries;
  collectLeafEntries(root_.get(), entries);

  std::ostringstream output;
  for (std::size_t i = 0; i < entries.size(); ++i) {
    if (i > 0) {
      output << '\n';
    }
    output << storage::serializeValue(entries[i].first) << '\t' << "r:" << entries[i].second;
  }

  return output.str();
}

Status BPlusTree::deserialize(const std::string& text)
{
  if (text.empty()) {
    return Status::ok();
  }

  std::istringstream stream(text);
  std::string line;

  while (std::getline(stream, line)) {
    if (line.empty()) continue;

    auto tabPos = line.find('\t');
    if (tabPos == std::string::npos) {
      return Status::error("invalid B+Tree serialized line: " + line);
    }

    auto key = deserializeKey(line.substr(0, tabPos));
    auto rowId = parseRowId(line.substr(tabPos + 1));

    auto status = insert(std::move(key), rowId);
    if (!status.isOk()) {
      return status;
    }
  }

  return Status::ok();
}

} // namespace sqllite
```

- [ ] **Step 3: Write B+Tree tests**

Create `tests/btree_tests.cpp`:

```cpp
#include "sqllite/btree.hpp"

#include <cassert>
#include <cstdint>
#include <string>

namespace {

void singleInsertAndSearch()
{
  sqllite::BPlusTree tree;
  assert(tree.empty());

  auto status = tree.insert(std::int64_t { 42 }, 1);
  assert(status.isOk());
  assert(!tree.empty());
  assert(tree.size() == 1);

  auto result = tree.search(std::int64_t { 42 });
  assert(result.isOk());
  assert(result.value() == 1);
}

void duplicateInsertReturnsError()
{
  sqllite::BPlusTree tree;
  assert(tree.insert(std::int64_t { 1 }, 1).isOk());

  auto status = tree.insert(std::int64_t { 1 }, 2);
  assert(!status.isOk());
}

void leafSplit()
{
  sqllite::BPlusTree tree;

  // order=4, max 3 keys per leaf. Insert 4 to trigger split.
  assert(tree.insert(std::int64_t { 1 }, 1).isOk());
  assert(tree.insert(std::int64_t { 2 }, 2).isOk());
  assert(tree.insert(std::int64_t { 3 }, 3).isOk());
  assert(tree.insert(std::int64_t { 4 }, 4).isOk());

  assert(tree.search(std::int64_t { 1 }).isOk());
  assert(tree.search(std::int64_t { 2 }).isOk());
  assert(tree.search(std::int64_t { 3 }).isOk());
  assert(tree.search(std::int64_t { 4 }).isOk());
  assert(!tree.search(std::int64_t { 5 }).isOk());
}

void rootSplitAndMultiLevelSearch()
{
  sqllite::BPlusTree tree;

  // Insert enough to create multiple levels.
  // order=4: after leaf splits create internal, insert more to split internal.
  for (int i = 1; i <= 20; ++i) {
    auto status = tree.insert(std::int64_t { i }, static_cast<sqllite::RowId>(i));
    assert(status.isOk());
  }

  // Verify all keys are findable.
  for (int i = 1; i <= 20; ++i) {
    auto result = tree.search(std::int64_t { i });
    assert(result.isOk());
    assert(result.value() == static_cast<sqllite::RowId>(i));
  }

  assert(!tree.search(std::int64_t { 0 }).isOk());
  assert(!tree.search(std::int64_t { 21 }).isOk());
}

void containsWorks()
{
  sqllite::BPlusTree tree;
  assert(tree.insert(std::int64_t { 5 }, 1).isOk());

  assert(tree.contains(std::int64_t { 5 }));
  assert(!tree.contains(std::int64_t { 6 }));
}

void textKeysWork()
{
  sqllite::BPlusTree tree;
  assert(tree.insert(std::string("alice"), 1).isOk());
  assert(tree.insert(std::string("bob"), 2).isOk());
  assert(tree.insert(std::string("carol"), 3).isOk());

  auto result = tree.search(std::string("bob"));
  assert(result.isOk());
  assert(result.value() == 2);
}

void serializeRoundTrip()
{
  sqllite::BPlusTree tree;
  assert(tree.insert(std::int64_t { 3 }, 3).isOk());
  assert(tree.insert(std::int64_t { 1 }, 1).isOk());
  assert(tree.insert(std::int64_t { 2 }, 2).isOk());

  auto text = tree.serialize();
  assert(!text.empty());

  sqllite::BPlusTree tree2;
  auto status = tree2.deserialize(text);
  assert(status.isOk());
  assert(tree2.size() == 3);

  assert(tree2.search(std::int64_t { 1 }).isOk());
  assert(tree2.search(std::int64_t { 2 }).isOk());
  assert(tree2.search(std::int64_t { 3 }).isOk());
}

void serializeWithTextKeys()
{
  sqllite::BPlusTree tree;
  assert(tree.insert(std::string("alice"), 1).isOk());
  assert(tree.insert(std::string("bob"), 2).isOk());

  auto text = tree.serialize();

  sqllite::BPlusTree tree2;
  assert(tree2.deserialize(text).isOk());

  auto result = tree2.search(std::string("alice"));
  assert(result.isOk());
  assert(result.value() == 1);
}

void buildFromSortedData()
{
  sqllite::BPlusTree tree;
  for (int i = 1; i <= 10; ++i) {
    assert(tree.insert(std::int64_t { i }, static_cast<sqllite::RowId>(i)).isOk());
  }

  auto text = tree.serialize();
  sqllite::BPlusTree tree2;
  assert(tree2.deserialize(text).isOk());
  assert(tree2.size() == 10);

  for (int i = 1; i <= 10; ++i) {
    assert(tree2.search(std::int64_t { i }).isOk());
  }
}

} // namespace

void runBTreeTests()
{
  singleInsertAndSearch();
  duplicateInsertReturnsError();
  leafSplit();
  rootSplitAndMultiLevelSearch();
  containsWorks();
  textKeysWork();
  serializeRoundTrip();
  serializeWithTextKeys();
  buildFromSortedData();
}
```

- [ ] **Step 4: Add btree.cpp to CMakeLists.txt**

In `CMakeLists.txt`, add to `sqllite_core` sources:
```cmake
src/btree.cpp
```

- [ ] **Step 5: Add btree_tests to CMakeLists.txt and test_main.cpp**

In `CMakeLists.txt`, add to `sqllite_tests` sources:
```cmake
tests/btree_tests.cpp
```

In `tests/test_main.cpp`, add forward declaration and call:
```cpp
void runBTreeTests();
```
Add `runBTreeTests();` in `main()`.

- [ ] **Step 6: Build and run B+Tree tests**

Run: `cmake --build build && ctest --test-dir build`
Expected: All tests pass.

---

### Task 3: IndexManager

**Files:**
- Create: `include/sqllite/index.hpp`
- Create: `src/index.cpp`
- Create: `tests/index_tests.cpp`
- Modify: `tests/test_main.cpp`
- Modify: `CMakeLists.txt`

- [ ] **Step 1: Write IndexManager header**

Create `include/sqllite/index.hpp`:

```cpp
#pragma once

#include "sqllite/btree.hpp"
#include "sqllite/result.hpp"
#include "sqllite/types.hpp"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace sqllite {

struct IndexDefinition {
  std::string name;
  std::string tableName;
  std::string columnName;
};

class IndexManager {
public:
  // Create a new unique index. The indexName must be unique across all tables.
  [[nodiscard]] Status createIndex(IndexDefinition definition);

  // Check if an index exists by name.
  [[nodiscard]] bool hasIndex(const std::string& indexName) const;

  // Find an index on a specific table and column. Returns nullopt if not found.
  [[nodiscard]] std::optional<IndexDefinition> findIndexOnColumn(
    const std::string& tableName,
    const std::string& columnName
  ) const;

  // Insert a key-rowId pair into the index. Returns error if key already exists (uniqueness violation).
  [[nodiscard]] Status insert(const std::string& indexName, Value key, RowId rowId);

  // Look up the rowId for a key in the given index.
  [[nodiscard]] Result<RowId> lookup(const std::string& indexName, const Value& key) const;

  // Check if a key exists in the given index.
  [[nodiscard]] bool contains(const std::string& indexName, const Value& key) const;

  // Get all indexes for a table.
  [[nodiscard]] std::vector<IndexDefinition> indexesForTable(const std::string& tableName) const;

  // Get all index names.
  [[nodiscard]] std::vector<std::string> indexNames() const;

  // Get the tree for direct access (used by Database for serialization).
  [[nodiscard]] const BPlusTree* getTree(const std::string& indexName) const;
  [[nodiscard]] const IndexDefinition* getDefinition(const std::string& indexName) const;

  // Deserialize index data into an existing tree. Called during Database::load().
  [[nodiscard]] Status loadIndexData(const std::string& indexName, const std::string& textData);

private:
  std::map<std::string, IndexDefinition> definitions_; // indexName -> definition
  std::map<std::string, BPlusTree> trees_;             // indexName -> B+Tree
};

} // namespace sqllite
```

- [ ] **Step 2: Write IndexManager implementation**

Create `src/index.cpp`:

```cpp
#include "sqllite/index.hpp"

#include <utility>

namespace sqllite {

Status IndexManager::createIndex(IndexDefinition definition)
{
  if (definitions_.contains(definition.name)) {
    return Status::error("index already exists");
  }

  // Check if this column already has an index.
  auto existing = findIndexOnColumn(definition.tableName, definition.columnName);
  if (existing.has_value()) {
    return Status::error("column already has an index");
  }

  definitions_[definition.name] = std::move(definition);
  trees_[definition.name] = BPlusTree();
  return Status::ok();
}

bool IndexManager::hasIndex(const std::string& indexName) const
{
  return definitions_.contains(indexName);
}

std::optional<IndexDefinition> IndexManager::findIndexOnColumn(
  const std::string& tableName,
  const std::string& columnName
) const
{
  for (const auto& [_, def] : definitions_) {
    if (def.tableName == tableName && def.columnName == columnName) {
      return def;
    }
  }
  return std::nullopt;
}

Status IndexManager::insert(const std::string& indexName, Value key, RowId rowId)
{
  auto iter = trees_.find(indexName);
  if (iter == trees_.end()) {
    return Status::error("index does not exist");
  }

  return iter->second.insert(std::move(key), rowId);
}

Result<RowId> IndexManager::lookup(const std::string& indexName, const Value& key) const
{
  auto iter = trees_.find(indexName);
  if (iter == trees_.end()) {
    return Result<RowId>::failure("index does not exist");
  }

  return iter->second.search(key);
}

bool IndexManager::contains(const std::string& indexName, const Value& key) const
{
  auto iter = trees_.find(indexName);
  if (iter == trees_.end()) {
    return false;
  }

  return iter->second.contains(key);
}

std::vector<IndexDefinition> IndexManager::indexesForTable(const std::string& tableName) const
{
  std::vector<IndexDefinition> result;
  for (const auto& [_, def] : definitions_) {
    if (def.tableName == tableName) {
      result.push_back(def);
    }
  }
  return result;
}

std::vector<std::string> IndexManager::indexNames() const
{
  std::vector<std::string> names;
  names.reserve(definitions_.size());
  for (const auto& [name, _] : definitions_) {
    names.push_back(name);
  }
  return names;
}

const BPlusTree* IndexManager::getTree(const std::string& indexName) const
{
  auto iter = trees_.find(indexName);
  if (iter == trees_.end()) {
    return nullptr;
  }
  return &iter->second;
}

const IndexDefinition* IndexManager::getDefinition(const std::string& indexName) const
{
  auto iter = definitions_.find(indexName);
  if (iter == definitions_.end()) {
    return nullptr;
  }
  return &iter->second;
}

Status IndexManager::loadIndexData(const std::string& indexName, const std::string& textData)
{
  auto iter = trees_.find(indexName);
  if (iter == trees_.end()) {
    return Status::error("index does not exist");
  }
  return iter->second.deserialize(textData);
}

} // namespace sqllite
```

- [ ] **Step 3: Write IndexManager tests**

Create `tests/index_tests.cpp`:

```cpp
#include "sqllite/index.hpp"

#include <cassert>
#include <cstdint>
#include <string>

namespace {

void createAndFindIndex()
{
  sqllite::IndexManager manager;

  sqllite::IndexDefinition def { "idx_users_id", "users", "id" };
  assert(manager.createIndex(std::move(def)).isOk());

  assert(manager.hasIndex("idx_users_id"));
  assert(!manager.hasIndex("idx_users_name"));

  auto found = manager.findIndexOnColumn("users", "id");
  assert(found.has_value());
  assert(found->name == "idx_users_id");

  auto notFound = manager.findIndexOnColumn("users", "name");
  assert(!notFound.has_value());
}

void duplicateIndexNameRejected()
{
  sqllite::IndexManager manager;

  sqllite::IndexDefinition def { "idx_users_id", "users", "id" };
  assert(manager.createIndex(def).isOk());

  sqllite::IndexDefinition def2 { "idx_users_id", "users", "id" };
  assert(!manager.createIndex(std::move(def2)).isOk());
}

void duplicateColumnIndexRejected()
{
  sqllite::IndexManager manager;

  sqllite::IndexDefinition def { "idx_users_id", "users", "id" };
  assert(manager.createIndex(def).isOk());

  sqllite::IndexDefinition def2 { "idx_users_id_2", "users", "id" };
  assert(!manager.createIndex(std::move(def2)).isOk());
}

void insertAndLookup()
{
  sqllite::IndexManager manager;
  sqllite::IndexDefinition def { "idx_users_id", "users", "id" };
  assert(manager.createIndex(std::move(def)).isOk());

  assert(manager.insert("idx_users_id", std::int64_t { 1 }, 1).isOk());
  assert(manager.insert("idx_users_id", std::int64_t { 2 }, 2).isOk());

  auto result = manager.lookup("idx_users_id", std::int64_t { 1 });
  assert(result.isOk());
  assert(result.value() == 1);

  result = manager.lookup("idx_users_id", std::int64_t { 2 });
  assert(result.isOk());
  assert(result.value() == 2);
}

void duplicateInsertRejected()
{
  sqllite::IndexManager manager;
  sqllite::IndexDefinition def { "idx_users_id", "users", "id" };
  assert(manager.createIndex(std::move(def)).isOk());

  assert(manager.insert("idx_users_id", std::int64_t { 1 }, 1).isOk());
  auto status = manager.insert("idx_users_id", std::int64_t { 1 }, 2);
  assert(!status.isOk());
}

void containsWorks()
{
  sqllite::IndexManager manager;
  sqllite::IndexDefinition def { "idx_users_id", "users", "id" };
  assert(manager.createIndex(std::move(def)).isOk());

  assert(manager.insert("idx_users_id", std::int64_t { 1 }, 1).isOk());

  assert(manager.contains("idx_users_id", std::int64_t { 1 }));
  assert(!manager.contains("idx_users_id", std::int64_t { 2 }));
}

void indexesForTable()
{
  sqllite::IndexManager manager;

  sqllite::IndexDefinition def1 { "idx_users_id", "users", "id" };
  sqllite::IndexDefinition def2 { "idx_users_name", "users", "name" };
  assert(manager.createIndex(std::move(def1)).isOk());
  assert(manager.createIndex(std::move(def2)).isOk());

  auto indexes = manager.indexesForTable("users");
  assert(indexes.size() == 2);

  auto empty = manager.indexesForTable("orders");
  assert(empty.empty());
}

} // namespace

void runIndexTests()
{
  createAndFindIndex();
  duplicateIndexNameRejected();
  duplicateColumnIndexRejected();
  insertAndLookup();
  duplicateInsertRejected();
  containsWorks();
  indexesForTable();
}
```

- [ ] **Step 4: Add index.cpp to CMakeLists.txt and tests**

In `CMakeLists.txt`, add to `sqllite_core`:
```cmake
src/index.cpp
```

Add to `sqllite_tests`:
```cmake
tests/index_tests.cpp
```

In `tests/test_main.cpp`, add:
```cpp
void runIndexTests();
```
And call `runIndexTests();` in `main()`.

- [ ] **Step 5: Build and run tests**

Run: `cmake --build build && ctest --test-dir build`
Expected: All tests pass (B+Tree + IndexManager + existing).

---

### Task 4: Database 集成 — Rowid 存储 + 索引序列化

**Files:**
- Modify: `include/sqllite/database.hpp`
- Modify: `src/storage/database.cpp`
- Modify: `tests/storage_tests.cpp`
- Modify: `tests/executor_tests.cpp`

- [ ] **Step 1: Update Database header**

Modify `include/sqllite/database.hpp`:

```cpp
#pragma once

#include "sqllite/catalog.hpp"
#include "sqllite/index.hpp"
#include "sqllite/result.hpp"
#include "sqllite/types.hpp"

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace sqllite {

class Database {
public:
  static Result<Database> open(std::filesystem::path path);

  [[nodiscard]] Status createTable(TableDefinition table);
  [[nodiscard]] Status insert(std::string tableName, Row row);
  [[nodiscard]] Result<std::vector<Row>> selectAll(const std::string& tableName) const;
  [[nodiscard]] Result<Row> selectByRowId(const std::string& tableName, RowId rowId) const;
  [[nodiscard]] Status createIndex(IndexDefinition definition, const TableDefinition& table);
  [[nodiscard]] std::optional<IndexDefinition> findIndexOnColumn(
    const std::string& tableName,
    const std::string& columnName
  ) const;
  [[nodiscard]] Result<TableDefinition> tableDefinition(const std::string& tableName) const;
  [[nodiscard]] std::vector<std::string> tableNames() const;

  const IndexManager& indexManager() const { return indexManager_; }

private:
  explicit Database(std::filesystem::path path);

  [[nodiscard]] Status load();
  [[nodiscard]] Status save() const;
  [[nodiscard]] Result<Row> normalizeRow(const TableDefinition& table, Row row) const;
  [[nodiscard]] Status validateRow(const TableDefinition& table, const Row& row) const;
  [[nodiscard]] Result<RowId> assignRowId(const std::string& tableName);

  std::filesystem::path path_;
  Catalog catalog_;
  std::map<std::string, std::map<RowId, Row>> rows_;
  std::map<std::string, RowId> nextRowId_;
  IndexManager indexManager_;
};

} // namespace sqllite
```

Key changes:
- `rows_` type changed from `std::map<std::string, std::vector<Row>>` to `std::map<std::string, std::map<RowId, Row>>`
- Added `nextRowId_` map
- Added `indexManager_` member
- Added new public methods: `selectByRowId`, `createIndex`, `findIndexOnColumn`, `indexManager()`
- Added private method: `assignRowId`

- [ ] **Step 2: Update database.cpp implementation**

Modify `src/storage/database.cpp`. The full file after changes:

```cpp
#include "sqllite/database.hpp"

#include "sqllite/date.hpp"
#include "storage/serializer.hpp"

#include <fstream>
#include <sstream>
#include <utility>

namespace sqllite {
namespace {

constexpr auto kHeader = "SQLLITE_DB_V1";
constexpr auto kTablePrefix = "TABLE ";
constexpr auto kColumnPrefix = "COLUMN ";
constexpr auto kDataMarker = "DATA";
constexpr auto kRowPrefix = "ROW ";
constexpr auto kEndTableMarker = "END_TABLE";
constexpr auto kIndexPrefix = "INDEX ";
constexpr auto kIndexDataMarker = "INDEX_DATA ";
constexpr auto kEndIndexMarker = "END_INDEX";

[[nodiscard]] bool startsWith(const std::string& text, const std::string& prefix)
{
  return text.rfind(prefix, 0) == 0;
}

[[nodiscard]] Result<DataType> parseDataType(const std::string& text)
{
  if (text == "INTEGER") {
    return Result<DataType>::success(DataType::Integer);
  }

  if (text == "TEXT") {
    return Result<DataType>::success(DataType::Text);
  }

  if (text == "DATE") {
    return Result<DataType>::success(DataType::Date);
  }

  return Result<DataType>::failure("unknown stored column type");
}

} // namespace

Database::Database(std::filesystem::path path)
  : path_(std::move(path))
{
}

Result<Database> Database::open(std::filesystem::path path)
{
  Database database(std::move(path));
  const auto status = database.load();
  if (!status.isOk()) {
    return Result<Database>::failure(status.message());
  }

  return Result<Database>::success(std::move(database));
}

Status Database::createTable(TableDefinition table)
{
  const auto tableName = table.name;
  const auto status = catalog_.createTable(std::move(table));
  if (!status.isOk()) {
    return status;
  }

  rows_[tableName] = {};
  nextRowId_[tableName] = 1;
  return save();
}

Status Database::insert(std::string tableName, Row row)
{
  const auto* table = catalog_.findTable(tableName);
  if (table == nullptr) {
    return Status::error("table does not exist");
  }

  const auto normalized = normalizeRow(*table, std::move(row));
  if (!normalized.isOk()) {
    return Status::error(normalized.error());
  }

  const auto validation = validateRow(*table, normalized.value());
  if (!validation.isOk()) {
    return validation;
  }

  // Check unique index constraints before assigning rowId.
  auto indexes = indexManager_.indexesForTable(tableName);
  for (const auto& index : indexes) {
    // Find the column index for this index's column.
    std::size_t colIndex = 0;
    bool found = false;
    for (std::size_t i = 0; i < table->schema.columns.size(); ++i) {
      if (table->schema.columns[i].name == index.columnName) {
        colIndex = i;
        found = true;
        break;
      }
    }

    if (!found) continue;

    const auto& value = normalized.value().values[colIndex];
    if (indexManager_.contains(index.name, value)) {
      return Status::error("duplicate key value violates unique index constraint");
    }
  }

  auto rowIdResult = assignRowId(tableName);
  if (!rowIdResult.isOk()) {
    return Status::error(rowIdResult.error());
  }

  RowId rowId = rowIdResult.value();
  rows_[tableName][rowId] = std::move(normalized.value());

  // Insert into all indexes for this table.
  for (const auto& index : indexes) {
    std::size_t colIndex = 0;
    for (std::size_t i = 0; i < table->schema.columns.size(); ++i) {
      if (table->schema.columns[i].name == index.columnName) {
        colIndex = i;
        break;
      }
    }

    auto insertStatus = indexManager_.insert(index.name, rows_[tableName][rowId].values[colIndex], rowId);
    if (!insertStatus.isOk()) {
      return insertStatus;
    }
  }

  return save();
}

Result<std::vector<Row>> Database::selectAll(const std::string& tableName) const
{
  if (!catalog_.hasTable(tableName)) {
    return Result<std::vector<Row>>::failure("table does not exist");
  }

  const auto iter = rows_.find(tableName);
  if (iter == rows_.end()) {
    return Result<std::vector<Row>>::success({});
  }

  std::vector<Row> result;
  result.reserve(iter->second.size());
  for (const auto& [_, row] : iter->second) {
    result.push_back(row);
  }

  return Result<std::vector<Row>>::success(std::move(result));
}

Result<Row> Database::selectByRowId(const std::string& tableName, RowId rowId) const
{
  if (!catalog_.hasTable(tableName)) {
    return Result<Row>::failure("table does not exist");
  }

  const auto tableIter = rows_.find(tableName);
  if (tableIter == rows_.end()) {
    return Result<Row>::failure("row not found");
  }

  const auto rowIter = tableIter->second.find(rowId);
  if (rowIter == tableIter->second.end()) {
    return Result<Row>::failure("row not found");
  }

  return Result<Row>::success(rowIter->second);
}

Result<TableDefinition> Database::tableDefinition(const std::string& tableName) const
{
  const auto* table = catalog_.findTable(tableName);
  if (table == nullptr) {
    return Result<TableDefinition>::failure("table does not exist");
  }

  return Result<TableDefinition>::success(*table);
}

std::vector<std::string> Database::tableNames() const
{
  return catalog_.tableNames();
}

Status Database::createIndex(IndexDefinition definition, const TableDefinition& table)
{
  // Validate column exists.
  bool columnExists = false;
  std::size_t colIndex = 0;
  for (std::size_t i = 0; i < table.schema.columns.size(); ++i) {
    if (table.schema.columns[i].name == definition.columnName) {
      columnExists = true;
      colIndex = i;
      break;
    }
  }

  if (!columnExists) {
    return Status::error("column does not exist");
  }

  auto status = indexManager_.createIndex(std::move(definition));
  if (!status.isOk()) {
    return status;
  }

  const auto& def = *indexManager_.getDefinition(indexManager_.indexNames().back());

  // Build index from existing rows.
  const auto tableName = def.tableName;
  auto allRows = selectAll(tableName);
  if (!allRows.isOk()) {
    return Status::error(allRows.error());
  }

  for (const auto& row : allRows.value()) {
    auto insertStatus = indexManager_.insert(def.name, row.values[colIndex], 0);
    if (!insertStatus.isOk()) {
      return Status::error("cannot create unique index: duplicate values exist");
    }
  }

  return Status::ok();
}

std::optional<IndexDefinition> Database::findIndexOnColumn(
  const std::string& tableName,
  const std::string& columnName
) const
{
  return indexManager_.findIndexOnColumn(tableName, columnName);
}

Result<RowId> Database::assignRowId(const std::string& tableName)
{
  auto iter = nextRowId_.find(tableName);
  if (iter == nextRowId_.end()) {
    return Result<RowId>::failure("table does not exist");
  }

  RowId rowId = iter->second;
  ++iter->second;
  return Result<RowId>::success(rowId);
}

Status Database::load()
{
  if (!std::filesystem::exists(path_)) {
    return Status::ok();
  }

  std::ifstream input(path_);
  if (!input.is_open()) {
    return Status::error("failed to open database file");
  }

  std::string line;
  if (!std::getline(input, line)) {
    return Status::ok();
  }

  if (line != kHeader) {
    return Status::error("unsupported database file format");
  }

  while (std::getline(input, line)) {
    if (line.empty()) {
      continue;
    }

    if (!startsWith(line, kTablePrefix)) {
      return Status::error("expected table block");
    }

    TableDefinition table;
    table.name = line.substr(std::string(kTablePrefix).size());
    std::map<RowId, Row> tableRows;
    std::vector<IndexDefinition> tableIndexes;
    bool sawEndTable = false;

    while (std::getline(input, line)) {
      if (startsWith(line, kColumnPrefix)) {
        const auto payload = line.substr(std::string(kColumnPrefix).size());
        const auto separator = payload.find(' ');
        if (separator == std::string::npos) {
          return Status::error("invalid column definition");
        }

        auto type = parseDataType(payload.substr(separator + 1));
        if (!type.isOk()) {
          return Status::error(type.error());
        }

        table.schema.columns.push_back({ payload.substr(0, separator), type.value() });
        continue;
      }

      if (startsWith(line, kIndexPrefix) && !startsWith(line, kIndexDataMarker)) {
        // INDEX idx_name ON column UNIQUE
        const auto payload = line.substr(std::string(kIndexPrefix).size());
        auto spacePos = payload.find(' ');
        if (spacePos == std::string::npos) {
          return Status::error("invalid index definition");
        }

        std::string indexName = payload.substr(0, spacePos);
        auto rest = payload.substr(spacePos + 1);
        if (!startsWith(rest, "ON ")) {
          return Status::error("invalid index definition");
        }

        auto onRest = rest.substr(3);
        spacePos = onRest.find(' ');
        std::string columnName;
        if (spacePos == std::string::npos) {
          columnName = onRest;
        } else {
          columnName = onRest.substr(0, spacePos);
        }

        tableIndexes.push_back({ std::move(indexName), table.name, std::move(columnName) });
        continue;
      }

      if (line == kDataMarker) {
        continue;
      }

      if (startsWith(line, kRowPrefix)) {
        auto row = storage::deserializeRow(line.substr(std::string(kRowPrefix).size()));
        if (!row.isOk()) {
          return Status::error(row.error());
        }

        auto rowIdResult = assignRowId(table.name);
        if (!rowIdResult.isOk()) {
          return Status::error(rowIdResult.error());
        }

        tableRows[rowIdResult.value()] = std::move(row.value());
        continue;
      }

      if (startsWith(line, kIndexDataMarker)) {
        auto indexName = line.substr(std::string(kIndexDataMarker).size());

        std::string indexData;
        while (std::getline(input, line)) {
          if (line == kEndIndexMarker) {
            break;
          }
          if (!indexData.empty()) {
            indexData += '\n';
          }
          indexData += line;
        }

        // Register index and load its data.
        for (const auto& idx : tableIndexes) {
          if (idx.name == indexName) {
            auto status = indexManager_.createIndex(IndexDefinition { idx.name, table.name, idx.columnName });
            if (!status.isOk()) {
              return status;
            }

            auto loadStatus = indexManager_.loadIndexData(indexName, indexData);
            if (!loadStatus.isOk()) {
              return loadStatus;
            }
            break;
          }
        }

        continue;
      }

      if (line == kEndTableMarker) {
        sawEndTable = true;
        break;
      }

      return Status::error("invalid table block");
    }

    if (!sawEndTable) {
      return Status::error("unterminated table block");
    }

    // Ensure nextRowId is set even if no rows.
    if (!nextRowId_.contains(table.name)) {
      nextRowId_[table.name] = 1;
    }
    // Update to max rowId + 1.
    if (!tableRows.empty()) {
      nextRowId_[table.name] = tableRows.rbegin()->first + 1;
    }

    const auto tableName = table.name;
    const auto status = catalog_.createTable(std::move(table));
    if (!status.isOk()) {
      return status;
    }

    rows_[tableName] = std::move(tableRows);
  }

  return Status::ok();
}

Status Database::save() const
{
  std::ofstream output(path_, std::ios::trunc);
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

    // Write index definitions.
    auto indexes = indexManager_.indexesForTable(tableName);
    for (const auto& index : indexes) {
      output << kIndexPrefix << index.name << " ON " << index.columnName << " UNIQUE" << '\n';
    }

    output << kDataMarker << '\n';

    const auto rowIter = rows_.find(tableName);
    if (rowIter != rows_.end()) {
      for (const auto& [_, row] : rowIter->second) {
        output << kRowPrefix << storage::serializeRow(row) << '\n';
      }

      // Write index data.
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

  return Status::ok();
}

Result<Row> Database::normalizeRow(const TableDefinition& table, Row row) const
{
  if (row.values.size() != table.schema.columns.size()) {
    return Result<Row>::failure("column count does not match value count");
  }

  for (std::size_t index = 0; index < row.values.size(); ++index) {
    if (table.schema.columns[index].type != DataType::Date) {
      continue;
    }

    if (std::holds_alternative<DateValue>(row.values[index])) {
      continue;
    }

    if (!std::holds_alternative<std::string>(row.values[index])) {
      return Result<Row>::failure("date column received non-date value");
    }

    auto parsed = parseDateLiteral(std::get<std::string>(row.values[index]));
    if (!parsed.isOk()) {
      return Result<Row>::failure(parsed.error());
    }

    row.values[index] = std::move(parsed.value());
  }

  return Result<Row>::success(std::move(row));
}

Status Database::validateRow(const TableDefinition& table, const Row& row) const
{
  if (row.values.size() != table.schema.columns.size()) {
    return Status::error("column count does not match value count");
  }

  for (std::size_t index = 0; index < row.values.size(); ++index) {
    const auto expected = table.schema.columns[index].type;
    const auto& value = row.values[index];

    if (expected == DataType::Integer && !std::holds_alternative<std::int64_t>(value)) {
      return Status::error("integer column received non-integer value");
    }

    if (expected == DataType::Text && !std::holds_alternative<std::string>(value)) {
      return Status::error("text column received non-text value");
    }

    if (expected == DataType::Date && !std::holds_alternative<DateValue>(value)) {
      return Status::error("date column received non-date value");
    }
  }

  return Status::ok();
}

} // namespace sqllite
```

- [ ] **Step 3: Update existing tests for rowid-based storage**

Modify `tests/storage_tests.cpp` — all assertions about row order should now use `contains` semantics instead of index-based access, since `selectAll` returns rows from a `map<RowId, Row>`. The existing test structure is fine since `selectAll` still returns `std::vector<Row>`, but we need to check that the data is correct regardless of ordering.

In `persistsInsertedRows()`, change:
```cpp
assert(rows.value().size() == 1);
assert(std::get<std::int64_t>(rows.value()[0].values[0]) == 1);
assert(std::get<std::string>(rows.value()[0].values[1]) == "alice");
```

This remains valid since there's only 1 row. No changes needed.

In `persistsDateValues()`, similarly valid with 1 row. No changes needed.

Actually, with a single row per table in these tests, the order doesn't matter. The tests should still pass. Verify by building and running.

- [ ] **Step 4: Build and run tests**

Run: `cmake --build build && ctest --test-dir build`
Expected: All tests pass.

---

### Task 5: Executor + Parser 集成

**Files:**
- Modify: `include/sqllite/statement.hpp`
- Modify: `src/executor/executor.cpp`
- Modify: `src/parser/parser.cpp`

- [ ] **Step 1: Add CreateIndexStatement to statement.hpp**

Modify `include/sqllite/statement.hpp`, add after `SelectStatement` and before the variant:

```cpp
struct CreateIndexStatement {
  std::string indexName;
  std::string tableName;
  std::string columnName;
};
```

Update the Statement variant:
```cpp
using Statement = std::variant<CreateTableStatement, InsertStatement, SelectStatement, CreateIndexStatement>;
```

- [ ] **Step 2: Add CREATE UNIQUE INDEX parsing**

In `src/parser/parser.cpp`, add a new `parseCreateIndex` function before `parseTokens`:

```cpp
[[nodiscard]] Result<Statement> parseCreateIndex(TokenCursor& cursor)
{
  if (!cursor.matchKeyword("INDEX")) {
    return Result<Statement>::failure("expected INDEX after CREATE UNIQUE");
  }

  auto indexName = cursor.consumeIdentifier("expected index name");
  if (!indexName.isOk()) {
    return Result<Statement>::failure(indexName.error());
  }

  if (!cursor.matchKeyword("ON")) {
    return Result<Statement>::failure("expected ON after index name");
  }

  auto tableName = cursor.consumeIdentifier("expected table name");
  if (!tableName.isOk()) {
    return Result<Statement>::failure(tableName.error());
  }

  if (!cursor.match(TokenType::LeftParen)) {
    return Result<Statement>::failure("expected '(' before column name");
  }

  auto columnName = cursor.consumeIdentifier("expected column name");
  if (!columnName.isOk()) {
    return Result<Statement>::failure(columnName.error());
  }

  if (!cursor.match(TokenType::RightParen)) {
    return Result<Statement>::failure("expected ')' after column name");
  }

  return Result<Statement>::success(CreateIndexStatement {
    indexName.value(),
    tableName.value(),
    columnName.value()
  });
}
```

In `parseTokens`, replace the existing CREATE handling block with:

```cpp
if (cursor.matchKeyword("CREATE")) {
    if (cursor.peek() != nullptr && upper(cursor.peek()->text) == "UNIQUE") {
      cursor.matchKeyword("UNIQUE");
      auto statement = parseCreateIndex(cursor);
      if (!statement.isOk()) {
        return statement;
      }

      [[maybe_unused]] const auto consumedSemicolon = cursor.match(TokenType::Semicolon);
      if (!cursor.isAtEnd()) {
        return Result<Statement>::failure("unexpected tokens after statement");
      }

      return statement;
    }

    auto statement = parseCreateTable(cursor);
    if (!statement.isOk()) {
      return statement;
    }

    [[maybe_unused]] const auto consumedSemicolon = cursor.match(TokenType::Semicolon);
    if (!cursor.isAtEnd()) {
      return Result<Statement>::failure("unexpected tokens after statement");
    }

    return statement;
}
```

- [ ] **Step 3: Update Executor to handle CreateIndexStatement and index-aware queries**

In `src/executor/executor.cpp`:

1. Update `execute()` to handle `CreateIndexStatement`:

```cpp
ExecutionResult Executor::execute(const Statement& statement)
{
  return std::visit(
    [this](const auto& typedStatement) {
      using StatementType = std::decay_t<decltype(typedStatement)>;

      if constexpr (std::is_same_v<StatementType, CreateTableStatement>) {
        return executeCreateTable(typedStatement);
      } else if constexpr (std::is_same_v<StatementType, InsertStatement>) {
        return executeInsert(typedStatement);
      } else if constexpr (std::is_same_v<StatementType, SelectStatement>) {
        return executeSelect(typedStatement);
      } else if constexpr (std::is_same_v<StatementType, CreateIndexStatement>) {
        return executeCreateIndex(typedStatement);
      }
    },
    statement);
}
```

2. Add `executeCreateIndex` method:

```cpp
ExecutionResult Executor::executeCreateIndex(const CreateIndexStatement& statement)
{
  auto tableResult = database_.tableDefinition(statement.tableName);
  if (!tableResult.isOk()) {
    return fail(tableResult.error());
  }

  auto status = database_.createIndex(
    IndexDefinition { statement.indexName, statement.tableName, statement.columnName },
    tableResult.value()
  );

  if (!status.isOk()) {
    return fail(status.message());
  }

  return ok("index created");
}
```

3. Update `executeSelect()` to use index when available. Replace the existing `if (statement.where.has_value())` block with:

```cpp
auto selectedRows = std::move(rows.value());
if (statement.where.has_value()) {
    const auto columnIndex = findColumnIndex(table.value(), statement.where->columnName);
    if (!columnIndex.isOk()) {
      return fail(columnIndex.error());
    }

    const auto columnType = table.value().schema.columns[columnIndex.value()].type;
    auto conditionValue = normalizeConditionValue(columnType, statement.where->value);
    if (!conditionValue.isOk()) {
      return fail(conditionValue.error());
    }

    // Check for index on this column for equality comparison.
    auto indexDef = database_.findIndexOnColumn(table.value().name, statement.where->columnName);
    if (indexDef.has_value() && statement.where->op == ComparisonOperator::Equal) {
      auto lookupResult = database_.indexManager().lookup(indexDef->name, conditionValue.value());
      if (!lookupResult.isOk()) {
        ExecutionResult result;
        result.success = true;
        result.message = "0 row(s)";
        result.columns.reserve(table.value().schema.columns.size());
        for (const auto& column : table.value().schema.columns) {
          result.columns.push_back(column.name);
        }
        return result;
      }

      auto rowResult = database_.selectByRowId(table.value().name, lookupResult.value());
      if (!rowResult.isOk()) {
        return fail(rowResult.error());
      }

      ExecutionResult result;
      result.success = true;
      result.rows.push_back(std::move(rowResult.value()));
      result.message = "1 row(s)";
      result.columns.reserve(table.value().schema.columns.size());
      for (const auto& column : table.value().schema.columns) {
        result.columns.push_back(column.name);
      }
      return result;
    }

    // Fall back to full table scan.
    std::vector<Row> filteredRows;
    for (const auto& row : selectedRows) {
      const auto comparison = compareValues(row.values[columnIndex.value()], conditionValue.value());
      if (matchesComparison(comparison, statement.where->op)) {
        filteredRows.push_back(row);
      }
    }

    selectedRows = std::move(filteredRows);
}
```

- [ ] **Step 4: Update Executor header to declare executeCreateIndex**

Add to `include/sqllite/executor.hpp`:
```cpp
[[nodiscard]] ExecutionResult executeCreateIndex(const CreateIndexStatement& statement);
```

- [ ] **Step 5: Build and run tests**

Run: `cmake --build build && ctest --test-dir build`
Expected: All tests pass. Parser can now parse CREATE UNIQUE INDEX, Executor handles it.

---

### Task 6: REPL + 端到端

**Files:**
- Modify: `src/cli/repl.cpp`

- [ ] **Step 1: Add `.indexes` meta command to REPL**

In `src/cli/repl.cpp`, find the `handleMetaCommand` method. Add a case for `.indexes`:

In the existing meta command handling (look for `.tables` handling), add:
```cpp
if (line == ".indexes") {
    auto indexes = database_.indexManager().indexNames();
    if (indexes.empty()) {
      output_ << "no indexes\n";
    } else {
      for (const auto& name : indexes) {
        auto def = database_.indexManager().getDefinition(name);
        if (def) {
          output_ << name << " ON " << def->tableName << "(" << def->columnName << ")\n";
        }
      }
    }
    return MetaCommandResult::Continue;
}
```

- [ ] **Step 2: Build and test**

Run: `cmake --build build`

Manual test:
```bash
echo -e "CREATE TABLE users (id INT, name TEXT);\nCREATE UNIQUE INDEX idx_users_id ON users(id);\nINSERT INTO users VALUES (1, 'alice');\nINSERT INTO users VALUES (2, 'bob');\nINSERT INTO users VALUES (1, 'carol');\nSELECT * FROM users WHERE id = 1;\n.indexes\n.exit" | ./build/sqllite test.db
```

Expected output:
```
table created
index created
1 row inserted
1 row inserted
error: duplicate key value violates unique index constraint
1 row(s)
1 | alice
idx_users_id ON users(id)
```

- [ ] **Step 3: Test persistence**

```bash
# Create and populate
echo -e "CREATE TABLE users (id INT, name TEXT);\nCREATE UNIQUE INDEX idx_users_id ON users(id);\nINSERT INTO users VALUES (1, 'alice');\nINSERT INTO users VALUES (2, 'bob');\n.exit" | ./build/sqllite test.db

# Reopen and verify
echo -e "SELECT * FROM users WHERE id = 1;\nINSERT INTO users VALUES (1, 'carol');\n.exit" | ./build/sqllite test.db
```

Expected: SELECT returns alice, INSERT fails with duplicate error.

- [ ] **Step 4: Clean up test file**

Run: `rm -f test.db`

---

### Task 7: 更新 Parser 测试 + Executor 测试

**Files:**
- Modify: `tests/parser_tests.cpp`
- Modify: `tests/executor_tests.cpp`

- [ ] **Step 1: Add CREATE UNIQUE INDEX parser test**

In `tests/parser_tests.cpp`, add a new test:

```cpp
void parsesCreateIndex()
{
  Parser parser;

  auto statement = parser.parseStatement("CREATE UNIQUE INDEX idx_users_id ON users(id);");
  assert(statement.isOk());

  const auto& createIndex = std::get<CreateIndexStatement>(statement.value());
  assert(createIndex.indexName == "idx_users_id");
  assert(createIndex.tableName == "users");
  assert(createIndex.columnName == "id");
}
```

Add `parsesCreateIndex();` to `runParserTests()`.

- [ ] **Step 2: Add executor integration tests for index queries**

In `tests/executor_tests.cpp`, add:

```cpp
void createsUniqueIndex()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "CREATE TABLE users (id INT, name TEXT);");
  executeSql(parser, executor, "CREATE UNIQUE INDEX idx_users_id ON users(id);");

  // Verify index exists by checking duplicate rejection.
  executeSql(parser, executor, "INSERT INTO users VALUES (1, 'alice');");

  auto insertDuplicate = parser.parseStatement("INSERT INTO users VALUES (1, 'bob');");
  assert(insertDuplicate.isOk());
  const auto result = executor.execute(insertDuplicate.value());
  assert(!result.success);

  std::filesystem::remove(path);
}

void selectUsesIndexForEquality()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "CREATE TABLE users (id INT, name TEXT);");
  executeSql(parser, executor, "CREATE UNIQUE INDEX idx_users_id ON users(id);");
  executeSql(parser, executor, "INSERT INTO users VALUES (1, 'alice');");
  executeSql(parser, executor, "INSERT INTO users VALUES (2, 'bob');");

  auto statement = parser.parseStatement("SELECT * FROM users WHERE id = 1;");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(result.success);
  assert(result.rows.size() == 1);
  assert(std::get<std::string>(result.rows[0].values[1]) == "alice");

  std::filesystem::remove(path);
}

void selectEmptyResultWithIndex()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "CREATE TABLE users (id INT, name TEXT);");
  executeSql(parser, executor, "CREATE UNIQUE INDEX idx_users_id ON users(id);");
  executeSql(parser, executor, "INSERT INTO users VALUES (1, 'alice');");

  auto statement = parser.parseStatement("SELECT * FROM users WHERE id = 999;");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(result.success);
  assert(result.rows.empty());
  assert(result.message == "0 row(s)");

  std::filesystem::remove(path);
}
```

Add calls to `runExecutorTests()`:
```cpp
createsUniqueIndex();
selectUsesIndexForEquality();
selectEmptyResultWithIndex();
```

- [ ] **Step 3: Build and run all tests**

Run: `cmake --build build && ctest --test-dir build`
Expected: All tests pass.

---

## Verification

After all tasks:

1. **Build**: `cmake --build build` — clean compilation, no warnings
2. **Tests**: `ctest --test-dir build` — all tests pass
3. **Manual CLI test**:
   ```bash
   ./build/sqllite demo.db
   CREATE TABLE users (id INT, name TEXT);
   CREATE UNIQUE INDEX idx_users_id ON users(id);
   INSERT INTO users VALUES (1, 'alice');
   INSERT INTO users VALUES (2, 'bob');
   INSERT INTO users VALUES (1, 'carol');  # → error: duplicate
   SELECT * FROM users WHERE id = 1;       # → 1 row, alice
   SELECT * FROM users WHERE name = 'bob'; # → 1 row (full scan, no index on name)
   .indexes                                # → idx_users_id ON users(id)
   .exit
   ```
4. **Persistence test**: Close and reopen `demo.db`, repeat SELECT and duplicate INSERT — both should behave identically.
