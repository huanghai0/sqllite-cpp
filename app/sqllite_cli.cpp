#include "sqllite/repl.hpp"

#include <iostream>

int main(int argc, char** argv)
{
  const auto databasePath = argc > 1 ? argv[1] : "sqllite.db";

  auto connection = sqllite::Connection::open(databasePath);
  if (!connection.isOk()) {
    std::cerr << "failed to open database: " << connection.error() << '\n';
    return 1;
  }

  sqllite::Repl repl(connection.value(), std::cin, std::cout);
  return repl.run();
}
