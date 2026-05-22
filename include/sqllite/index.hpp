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
  [[nodiscard]] Status createIndex(IndexDefinition definition);
  [[nodiscard]] bool hasIndex(const std::string& indexName) const;
  [[nodiscard]] std::optional<IndexDefinition> findIndexOnColumn(
    const std::string& tableName,
    const std::string& columnName
  ) const;
  [[nodiscard]] Status insert(const std::string& indexName, Value key, RowId rowId);
  [[nodiscard]] Result<RowId> lookup(const std::string& indexName, const Value& key) const;
  [[nodiscard]] bool contains(const std::string& indexName, const Value& key) const;
  [[nodiscard]] std::vector<IndexDefinition> indexesForTable(const std::string& tableName) const;
  [[nodiscard]] std::vector<std::string> indexNames() const;
  [[nodiscard]] const BPlusTree* getTree(const std::string& indexName) const;
  [[nodiscard]] const IndexDefinition* getDefinition(const std::string& indexName) const;
  [[nodiscard]] Status loadIndexData(const std::string& indexName, const std::string& textData);

  // Remove a key from the index's B+Tree. Returns error if key not found.
  [[nodiscard]] Status remove(const std::string& indexName, const Value& key);

  // Drop an index entirely (used for rollback on createIndex failure).
  void dropIndex(const std::string& indexName);

  [[nodiscard]] IndexManager clone() const;

  void setFromClone(const IndexManager& other);

private:
  std::map<std::string, IndexDefinition> definitions_;
  std::map<std::string, BPlusTree> trees_;
};

} // namespace sqllite
