#include "sqllite/database.hpp"
#include "sqllite/repl.hpp"

#include <iostream>

int main(int argc, char** argv)
{
  const auto databasePath = argc > 1 ? argv[1] : "sqllite.db";

  auto database = sqllite::Database::open(databasePath);
  if (!database.isOk()) {
    std::cerr << "failed to open database: " << database.error() << '\n';
    return 1;
  }

  sqllite::Repl repl(database.value(), std::cin, std::cout);
  return repl.run();
}
