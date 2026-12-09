#include "sqllite/index.hpp"
#include "sqllite/btree.hpp"
#include "sqllite/logger.hpp"
#include "sqllite/result.hpp"
#include "sqllite/types.hpp"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace sqllite {

Status IndexManager::createIndex(IndexDefinition definition)
{
  SQLLITE_LOG_DEBUG("IndexManager::createIndex: index={}", definition.name);
  if (definitions_.contains(definition.name)) {
    SQLLITE_LOG_WARN("createIndex failed: index already exists");
    return Status::error("index already exists");
  }

  auto existing = findIndexOnColumn(definition.tableName, definition.columnName);
  if (existing.has_value()) {
    SQLLITE_LOG_WARN("createIndex failed: column already has an index");
    return Status::error("column already has an index");
  }

  std::string name = definition.name;
  definitions_[name] = std::move(definition);
  trees_.try_emplace(name);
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

Status IndexManager::remove(const std::string& indexName, const Value& key)
{
  auto iter = trees_.find(indexName);
  if (iter == trees_.end()) {
    return Status::error("index does not exist");
  }
  return iter->second.remove(key);
}

void IndexManager::dropIndex(const std::string& indexName)
{
  trees_.erase(indexName);
  definitions_.erase(indexName);
}

IndexManager IndexManager::clone() const
{
  IndexManager cloned;
  cloned.definitions_ = definitions_;
  for (const auto& [name, tree] : trees_) {
    cloned.trees_[name] = tree.clone();
  }
  return cloned;
}

void IndexManager::setFromClone(const IndexManager& other)
{
  definitions_ = other.definitions_;
  trees_.clear();
  for (const auto& [name, tree] : other.trees_) {
    trees_[name] = tree.clone();
  }
}

} // namespace sqllite
