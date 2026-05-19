# B+Tree 唯一索引设计文档

- **日期**: 2026-05-19
- **阶段**: 第一阶段 — 单列唯一索引、rowid 定位、插入唯一性校验、WHERE 等值查询命中索引

## 目标

实现学习型 B+Tree 索引系统，使查询在存在唯一索引时走索引而非全表扫描，并在插入时强制唯一性约束。

### 范围内

- `CREATE UNIQUE INDEX index_name ON table_name(column_name)`
- 唯一索引约束：插入重复值时报错
- `WHERE indexed_column = value` 查询走索引
- 索引结构独立于表数据，后续可扩展

### 范围外

- 多列联合索引、普通非唯一索引、`DROP INDEX`
- `AND` / `OR` 组合条件、范围扫描
- 二进制页格式（保持文本格式）

---

## 1. 架构概览

```
┌─────────────────────────────────────────────────────┐
│                    Executor                          │
│                                                      │
│  executeSelect():                                    │
│    if WHERE op == Equal AND column has UNIQUE INDEX: │
│      → Database::selectByIndex()                     │
│    else:                                             │
│      → 全表扫描（现有逻辑）                           │
│                                                      │
│  executeInsert():                                    │
│    if column has UNIQUE INDEX:                       │
│      → IndexManager::contains(value)                 │
│      → if exists: error("duplicate key")             │
│      → else: insert into index + table               │
└─────────────────────────────────────────────────────┘
                          │
┌─────────────────────────────────────────────────────┐
│                    Database                          │
│                                                      │
│  变更:                                                │
│    rows_: map<string, map<uint64_t, Row>>  ← vector  │
│    nextRowId_: map<string, uint64_t>                 │
│    indexManager_: IndexManager                       │
│                                                      │
│  新增方法:                                            │
│    selectByIndex(tableName, indexName, value)        │
│    createIndex(indexName, tableName, columnName)     │
│                                                      │
│  变更方法:                                            │
│    insert()    → 分配 rowid，同步索引                  │
│    save/load   → 序列化 INDEX 块                      │
└─────────────────────────────────────────────────────┘
                          │
┌─────────────────────────────────────────────────────┐
│                  IndexManager                        │
│                                                      │
│  indexes_: map<string, IndexDefinition>              │
│  trees_: map<string, BPlusTree>                      │
│                                                      │
│  createIndex()  → 从现有行构建 B+Tree                 │
│  lookup()       → 搜索 key，返回 rowid                │
│  contains()     → 检查 key 是否存在                   │
│  insert()       → 插入 key → rowid                   │
│  delete()       → 删除 key（未来扩展）                 │
└─────────────────────────────────────────────────────┘
                          │
┌─────────────────────────────────────────────────────┐
│                   BPlusTree                          │
│                                                      │
│  order: uint32_t  (默认 4)                           │
│  root: unique_ptr<Node>                              │
│                                                      │
│  InternalNode: keys[] + children[]                   │
│  LeafNode:     keys[] + rowIds[] + nextLeaf          │
│                                                      │
│  Operations: insert, search, contains, serialize     │
└─────────────────────────────────────────────────────┘
```

## 2. B+Tree 数据结构

### 2.1 节点结构

```cpp
// include/sqllite/btree.hpp

enum class NodeKind { Internal, Leaf };

struct LeafNode {
  bool isLeaf = true;
  std::vector<Key> keys;       // Key = std::variant<int64_t, std::string, DateValue>
  std::vector<uint64_t> rowIds; // 与 keys 一一对应
  LeafNode* nextLeaf = nullptr; // 范围扫描预留，第一阶段为 nullptr
};

struct InternalNode {
  bool isLeaf = false;
  std::vector<Key> keys;
  std::vector<std::unique_ptr<Node>> children;
  // invariant: children.size() == keys.size() + 1
};
```

### 2.2 分裂规则 (order = 4)

- 叶子节点最多容纳 `order - 1 = 3` 个 key
- 插入第 4 个 key 时，分裂为左(2)、右(2)两个节点
- 中间 key（第 3 个）上提到父节点
- 根节点分裂时创建新的 InternalNode 作为新根
- 内部节点遵循相同的分裂规则

### 2.3 比较函数

复用 `src/executor/executor.cpp` 中已有的 `compareValues()`，提取到 `include/sqllite/types.hpp` 作为公共函数。

## 3. 文件扩展

### 3.1 索引声明

在 TABLE 块内、DATA 标记之前添加 `INDEX` 声明：

```text
TABLE users
COLUMN id INTEGER
COLUMN name TEXT
INDEX idx_users_id ON id UNIQUE
DATA
...
```

### 3.2 索引数据

在 DATA 块内，ROW 数据之后、END_TABLE 之前添加 `INDEX_DATA` 块：

```text
DATA
ROW i:1	s:alice
ROW i:2	s:bob
ROW i:3	s:carol
INDEX_DATA idx_users_id
i:1	r:1
i:2	r:2
i:3	r:3
END_INDEX
END_TABLE
```

- `INDEX_DATA` 后跟排序后的 `(key, rowid)` 叶子节点条目
- key 编码复用现有 `i:`/`s:`/`d:` 前缀
- rowid 编码为 `r:<uint64>`
- 加载时从排序列表重建 B+Tree 结构

## 4. 层间交互

### 4.1 Database 方法变更

| 方法 | 变更 |
|------|------|
| `createTable()` | 同时初始化空的 rowStore 和 nextRowId = 1 |
| `insert()` | 分配 rowid 写入 rowStore；如有唯一索引先检查重复 |
| `selectAll()` | 从 rowStore.values() 收集所有行（语义不变） |
| `selectByIndex()` | **新增**，通过 B+Tree 定位 rowid，再从 rowStore 取行 |
| `createIndex()` | **新增**，验证列存在，遍历现有行构建 B+Tree |
| `findIndexOnColumn()` | **新增**，检查列上是否有唯一索引 |
| `save()` | 序列化 INDEX 声明和 INDEX_DATA 块 |
| `load()` | 解析 INDEX 声明，从 INDEX_DATA 重建 B+Tree |

### 4.2 Executor 变更

**executeSelect()** 增加索引检测：
1. 获取表的索引列表
2. 如果有 WHERE 条件且 WHERE 列上有唯一索引且 op == Equal → `Database::selectByIndex()`
3. 否则 → 全表扫描（现有逻辑不变）

**executeInsert()** 增加唯一性校验：
1. 检查表是否对该列有唯一索引
2. 如果有 → `IndexManager::contains(value)`，存在则报错
3. 正常插入，同时插入索引

### 4.3 Parser 变更

新增解析 `CREATE UNIQUE INDEX idx_name ON table(col)` 语法：
- 解析出 indexName, tableName, columnName
- 生成 `CreateIndexStatement` 结构体

## 5. Statement 扩展

```cpp
// include/sqllite/statement.hpp

struct CreateIndexStatement {
  std::string indexName;
  std::string tableName;
  std::string columnName;
};

using Statement = std::variant<
  CreateTableStatement,
  InsertStatement,
  SelectStatement,
  CreateIndexStatement   // 新增
>;
```

## 6. 错误处理

| 场景 | 错误信息 |
|------|----------|
| INSERT 重复值 | `duplicate key value violates unique index constraint` |
| 在已有重复数据的列上创建唯一索引 | `cannot create unique index: duplicate values exist` |
| 创建已存在名称的索引 | `index already exists` |
| 在已索引的列上再建索引 | `column already has an index` |
| WHERE 列有索引但 op != Equal | 回退全表扫描（非错误） |

## 7. 测试矩阵

### 7.1 B+Tree 单元测试 (`tests/btree_tests.cpp`)

- 单节点插入后 search 返回正确 rowid
- 叶子分裂后两棵叶子均可 search
- 根分裂后三层树结构正确
- contains 对存在和不存在的 key 均返回正确结果
- serialize → 文本 → load → search 结果一致
- 从排序数据批量构建 B+Tree

### 7.2 IndexManager 测试 (`tests/index_tests.cpp`)

- createIndex 后 lookup 找到已有行
- insert 新行后 lookup 可查
- insert 重复值时 contains 检测生效
- 对已有重复数据的列 createIndex 应报错

### 7.3 Executor 集成测试

- CREATE UNIQUE INDEX → 索引存在
- INSERT 唯一值 → 成功
- INSERT 重复值 → 报错
- WHERE col = value (有索引) → 命中索引，返回正确行
- WHERE col = value (无索引) → 全表扫描
- SELECT * FROM empty table WHERE (有索引) → 空结果

### 7.4 Storage 集成测试

- 创建索引 → 插入数据 → save → close → open → 索引数据完整
- reopen 后重复值仍然报错

## 8. 落地步骤

按依赖顺序，分 6 个步骤：

### Step 1: 基础设施
- 将 `compareValues()` 从 `executor.cpp` 提取到 `include/sqllite/types.hpp`
- 在 `types.hpp` 添加 `using RowId = uint64_t;`

### Step 2: B+Tree 核心
- 新建 `include/sqllite/btree.hpp`、`src/btree.cpp`
- 实现 Node/InternalNode/LeafNode 结构
- 实现 insert、search、contains
- 实现叶子分裂和根分裂
- 新建 `tests/btree_tests.cpp`，添加 `runBTreeTests()` 到 `test_main.cpp`

### Step 3: 索引管理层
- 新建 `include/sqllite/index.hpp`、`src/index.cpp`
- 实现 `IndexDefinition`（name, tableName, columnName）
- 实现 `IndexManager`（createIndex, lookup, contains, insert）
- 新建 `tests/index_tests.cpp`

### Step 4: Database 集成
- 修改 `Database`：`rows_` → `map<string, map<uint64_t, Row>>`
- 添加 `nextRowId_` 计数器
- 新增 `selectByIndex()`、`createIndex()`、`findIndexOnColumn()`
- 修改 `save()`/`load()` 支持 INDEX 序列化
- 修改 `insert()` 集成唯一性校验
- 更新 `tests/storage_tests.cpp` 和 `tests/executor_tests.cpp`

### Step 5: Executor & Parser 集成
- 修改 `executor.cpp`：SELECT 检测索引，INSERT 检测唯一约束
- 修改 `parser.cpp`：解析 `CREATE UNIQUE INDEX`
- 修改 `statement.hpp`：新增 `CreateIndexStatement`

### Step 6: REPL 与端到端
- 新增 REPL 元命令 `.indexes` 列出所有索引
- 端到端手动测试：CLI 创建表 → 创建索引 → 插入 → 查询 → 持久化 → 重启
