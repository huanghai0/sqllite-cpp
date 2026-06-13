cmake_minimum_required(VERSION 3.20)

# Default to clang/clang++ if no compiler is explicitly set
if(NOT CMAKE_C_COMPILER)
  set(CMAKE_C_COMPILER clang)
endif()
if(NOT CMAKE_CXX_COMPILER)
  set(CMAKE_CXX_COMPILER clang++)
endif()

project(
  sqllite
  VERSION 0.1.0
  DESCRIPTION "A learning-oriented SQLite clone written in C++20"
  LANGUAGES CXX
)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(SQLLITE_ENABLE_TESTS "Build sqllite tests" ON)

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")
include(ProjectOptions)

find_package(spdlog REQUIRED)

add_library(
  sqllite_core
  src/btree.cpp
  src/index.cpp
  src/catalog/catalog.cpp
  src/cli/repl.cpp
  src/executor/executor.cpp
  src/parser/parser.cpp
  src/connection.cpp
  src/date.cpp
  src/storage/database.cpp
  src/storage/serializer.cpp
  src/storage/file_lock.cpp
  src/types.cpp
)

target_compile_features(sqllite_core PUBLIC cxx_std_20)
set_target_properties(sqllite_core PROPERTIES CXX_EXTENSIONS OFF)

target_include_directories(
  sqllite_core
  PUBLIC
    ${PROJECT_SOURCE_DIR}/include
  PRIVATE
    ${PROJECT_SOURCE_DIR}/src
)

sqllite_enable_warnings(sqllite_core)

target_link_libraries(sqllite_core PRIVATE spdlog::spdlog)

add_executable(sqllite app/sqllite_cli.cpp)
target_link_libraries(sqllite PRIVATE sqllite_core)
target_compile_features(sqllite PRIVATE cxx_std_20)
set_target_properties(sqllite PROPERTIES CXX_EXTENSIONS OFF)
sqllite_enable_warnings(sqllite)

if(SQLLITE_ENABLE_TESTS)
  enable_testing()

  add_executable(
    sqllite_tests
    tests/btree_tests.cpp
    tests/index_tests.cpp
    tests/date_tests.cpp
    tests/executor_tests.cpp
    tests/parser_tests.cpp
    tests/storage_tests.cpp
    tests/concurrency_tests.cpp
    tests/connection_tests.cpp
    tests/test_main.cpp
  )
  target_link_libraries(sqllite_tests PRIVATE sqllite_core)
  target_compile_features(sqllite_tests PRIVATE cxx_std_20)
  set_target_properties(sqllite_tests PROPERTIES CXX_EXTENSIONS OFF)
  sqllite_enable_warnings(sqllite_tests)

  add_test(NAME sqllite_tests COMMAND sqllite_tests)
endif()
