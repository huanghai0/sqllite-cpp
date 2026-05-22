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

void cloneIndexManagerIsIndependent()
{
  sqllite::IndexManager manager;
  assert(manager.createIndex(sqllite::IndexDefinition{"idx1", "users", "id"}).isOk());

  assert(manager.insert("idx1", std::int64_t{1}, 1).isOk());
  assert(manager.insert("idx1", std::int64_t{2}, 2).isOk());

  auto cloned = manager.clone();

  assert(cloned.hasIndex("idx1"));
  assert(cloned.lookup("idx1", std::int64_t{1}).value() == 1);
  assert(cloned.indexNames().size() == manager.indexNames().size());

  assert(cloned.remove("idx1", std::int64_t{1}).isOk());
  assert(!cloned.lookup("idx1", std::int64_t{1}).isOk());
  assert(manager.lookup("idx1", std::int64_t{1}).value() == 1);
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
  cloneIndexManagerIsIndependent();
}
