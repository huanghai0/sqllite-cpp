#pragma once

#include "sqllite/result.hpp"
#include "sqllite/types.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace sqllite {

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

  // Serialize all leaf entries as sorted text lines.
  // Each line: "key_encoding\tr:rowId"
  [[nodiscard]] std::string serialize() const;

  // Rebuild the tree from serialized text.
  [[nodiscard]] Status deserialize(const std::string& text);

  // Return total number of entries across all leaves.
  [[nodiscard]] std::size_t size() const;

  // Remove a key from the tree. Returns error if key not found.
  [[nodiscard]] Status remove(const Value& key);

  // Return a deep copy of this tree, including relinked nextLeaf pointers.
  [[nodiscard]] BPlusTree clone() const;

private:
  uint32_t order_;
  std::unique_ptr<BTreeNode> root_;

  void ensureRoot();
};

} // namespace sqllite
