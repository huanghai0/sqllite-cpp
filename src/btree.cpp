#include "sqllite/btree.hpp"
#include "sqllite/logger.hpp"

#include "storage/serializer.hpp"

#include <algorithm>
#include <charconv>
#include <functional>
#include <iterator>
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
  if (result.status == InsertStatus::Duplicate) {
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
    newInternal->children.insert(
      newInternal->children.end(),
      std::make_move_iterator(internal->children.begin() + static_cast<long>(mid + 1)),
      std::make_move_iterator(internal->children.end())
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

  SQLLITE_LOG_TRACE("BPlusTree::search: key={}", valueToString(key));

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
      SQLLITE_LOG_TRACE("BPlusTree::search: found, rowId={}", leaf->rowIds[i]);
      return Result<RowId>::success(leaf->rowIds[i]);
    }
  }

  SQLLITE_LOG_TRACE("BPlusTree::search: not found");
  return Result<RowId>::failure("key not found");
}

bool BPlusTree::contains(const Value& key) const
{
  auto result = search(key);
  return result.isOk();
}

Status BPlusTree::insert(Value key, RowId rowId)
{
  SQLLITE_LOG_TRACE("BPlusTree::insert: key={} rowId={}", valueToString(key), rowId);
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

Status BPlusTree::remove(const Value& key)
{
  SQLLITE_LOG_TRACE("BPlusTree::remove: key={}", valueToString(key));
  std::vector<std::pair<Value, RowId>> entries;
  collectLeafEntries(root_.get(), entries);

  bool found = false;
  entries.erase(
    std::remove_if(entries.begin(), entries.end(), [&](const auto& entry) {
      if (!found && compareValues(entry.first, key) == 0) {
        found = true;
        return true;
      }
      return false;
    }),
    entries.end()
  );

  if (!found) {
    return Status::error("key not found in B+Tree");
  }

  root_.reset();
  for (auto& entry : entries) {
    auto status = insert(std::move(entry.first), entry.second);
    if (!status.isOk()) {
      return status;
    }
  }

  return Status::ok();
}

BPlusTree BPlusTree::clone() const
{
  BPlusTree cloned(order_);
  if (root_ == nullptr) {
    return cloned;
  }

  std::function<BTreeNode*(const BTreeNode*)> cloneNode =
    [&](const BTreeNode* node) -> BTreeNode* {
    if (node == nullptr) return nullptr;
    if (node->isLeaf()) {
      const auto* leaf = static_cast<const BTreeLeaf*>(node);
      auto* clone = new BTreeLeaf();
      clone->keys = leaf->keys;
      clone->rowIds = leaf->rowIds;
      clone->nextLeaf = nullptr;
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

  std::vector<BTreeLeaf*> clonedLeaves;
  auto collectLeaves = [&](auto& self, BTreeNode* node) -> void {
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
  collectLeaves(collectLeaves, cloned.root_.get());

  for (std::size_t i = 0; i + 1 < clonedLeaves.size(); ++i) {
    clonedLeaves[i]->nextLeaf = clonedLeaves[i + 1];
  }

  return cloned;
}

} // namespace sqllite
