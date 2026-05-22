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

  for (int i = 1; i <= 20; ++i) {
    auto status = tree.insert(std::int64_t { i }, static_cast<sqllite::RowId>(i));
    assert(status.isOk());
  }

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
  cloneTreeMatchesOriginal();
  cloneEmptyTreeIsEmpty();
}
