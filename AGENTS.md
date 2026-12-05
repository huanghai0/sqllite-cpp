# Repository Guidelines

## Project Overview

`sqllite` is a C++20, learning-oriented SQLite clone. It exposes a CLI REPL and an embeddable `Connection` API over a single-file database. Scope is deliberately narrow: `CREATE TABLE`, `CREATE UNIQUE INDEX`, `INSERT`, `SELECT *` (with `WHERE`/`AND`/`LIKE`/`ORDER BY`/`LIMIT`/`OFFSET`), `UPDATE`, `DELETE`, `BEGIN`/`COMMIT`/`ROLLBACK`, plus B+Tree-backed unique-index enforcement. There is no pager, WAL, or SQLite file compatibility.

## Architecture & Data Flow

```mermaid
flowchart LR
  CLI[app/sqllite_cli.cpp] --> REPL[Repl]
  APP[Embedding app] --> Conn[Connection]
  REPL --> Conn
  Conn --> Parser[Parser]
  Parser --> Stmt[Statement variant]
  Stmt --> Executor[Executor]
  Executor --> DB[Database]
  DB --> Catalog[Catalog]
  DB --> Rows[rows_ map]
  DB --> Index[IndexManager / BPlusTree]
  DB --> Ser[Serializer]
  Ser --> File[(single .db file)]
```

- **Pipeline:** `Connection::execute(sql)` → `Parser::parseStatement` → `Statement` → `Executor::execute` → `Database`. The parser is hand-written recursive descent with a private tokenizer; statements are plain structs in a `std::variant` (`include/sqllite/statement.hpp`), not a class hierarchy.
- **Dispatch:** `Executor::execute` uses `std::visit` + `if constexpr`, one `executeX(const XStatement&)` branch per variant alternative (`src/executor/executor.cpp:188`). Adding a variant alternative without a branch is a compile error.
- **Database state:** `Catalog catalog_`, `std::map<std::string, std::map<RowId, Row>> rows_`, `nextRowId_`, `IndexManager indexManager_`, transaction snapshot, `writeMutex_`, `fileLock_` (`include/sqllite/database.hpp:62`). `RowId` is auto-assigned, never reused, and is the stable reference used by indexes.
- **Writes:** mutators take `writeMutex_`. In autocommit, each mutation takes a `FileLockGuard` on `<db>.lock`, then `save()`. In a transaction, `save()` is skipped until `COMMIT`; `BEGIN` snapshots rows/IDs/catalog and deep-clones `IndexManager`.
- **Persistence:** full-file rewrite. `save()` builds the entire image in memory, writes `<db>.tmp`, `fsync`s, renames over the DB, then best-effort `fsync`s the parent directory (`src/storage/database.cpp:875`). `load()` restores rows, indexes, and `nextRowId = maxRowId + 1`.
- **Indexes:** unique indexes enforce constraints and are maintained on INSERT/UPDATE/DELETE; they are serialized as binary blobs. Current `SELECT` does **not** use them (see Gotchas).
- **Concurrency:** in-process `std::mutex` plus POSIX `fcntl(F_SETLK, F_WRLCK)` on `<db>.lock`. `BEGIN` holds the file lock until COMMIT/ROLLBACK. Opening/reading does not lock. `FileLock` itself is not thread-safe; callers synchronize.
- **Errors:** `Result<T>`/`Status` carry human-readable strings. The only explicit exception is `Result::value()` on a failed result; there are no `try`/`catch` blocks. Never call `value()` without `isOk()`.

## Key Directories

| Path | Purpose |
|---|---|
| `include/sqllite/` | Public API: `connection.hpp`, `database.hpp`, `parser.hpp`, `executor.hpp`, `statement.hpp`, `types.hpp`, `date.hpp`, `catalog.hpp`, `index.hpp`, `btree.hpp`, `file_lock.hpp`, `result.hpp`, `repl.hpp`, `logger.hpp` |
| `src/parser/` | Tokenizer, recursive-descent parser, statement construction |
| `src/executor/` | Statement dispatch and query execution |
| `src/storage/` | `database.cpp` (state, locking, save/load), private `serializer.{hpp,cpp}` binary codec, `file_lock.cpp` |
| `src/catalog/` | Table-definition registry |
| `src/cli/` | Line-oriented REPL and meta-commands |
| `src/btree.cpp`, `src/index.cpp` | B+Tree implementation and unique-index manager |
| `app/` | CLI entry point |
| `tests/` | Assertion-based tests, one file per subsystem |
| `docs/` | `sql-subset.md`, authoritative `file-format.md`; `superpowers/` and `library-productionization-design.md` are historical/roadmap, not current status |
| `memory/` | Engineering invariants learned from past bugs (map keys, persist after mutation, index rollback) |

## Development Commands

Prerequisite: spdlog installed system-wide (e.g. `brew install spdlog` on macOS, `sudo dnf install spdlog-devel` on Fedora). CMake discovers it with `find_package(spdlog REQUIRED)`.

```sh
# Configure + build (Debug is required for meaningful tests; asserts are compiled out under NDEBUG)
cmake -DCMAKE_BUILD_TYPE=Debug -S . -B build
cmake --build build -j

# Run all tests
ctest --test-dir build --output-on-failure
./build/sqllite_tests          # direct; a passing run prints nothing

# Run the REPL
./build/sqllite demo.db        # defaults to sqllite.db without an argument

# Rebuild only the test target
cmake --build build --target sqllite_tests

# Skip tests at configure time
cmake -DSQLLITE_ENABLE_TESTS=OFF -S . -B build
```

- There is **no CI, no `scripts/`, no root `Makefile`, no test filter, and no coverage tooling**. `tests/test_main.cpp` always runs every suite.
- There is **no `.clang-format`/`.clang-tidy` file and no format/lint CMake target**. `.clangd` enables clang-tidy `performance-*`/`bugprone-*` in the editor; compile warnings are `-Wall -Wextra -Wpedantic` without `-Werror`.
- `.clangd` hardcodes `CompilationDatabase: build`; configure into `build/` or editor diagnostics break.
- Build with clang by default; override with `-DCMAKE_CXX_COMPILER=...` and a separate build directory.

## Code Conventions & Common Patterns

- **Formatting:** C++20, 2-space indent, Allman braces for functions/classes, `#pragma once`, `} // namespace sqllite`. No formatter enforces this; match surrounding code.
- **Naming:** `PascalCase` types, `camelCase` functions/variables, trailing `_` for members (`path_`, `rows_`, `inTransaction_`), `kPascalCase` compile-time constants (`kDefaultOrder`, `kFormatVersion`), `SQLLITE_LOG_*` macros. Test functions are `lowerCamelCase` behavior phrases.
- **`[[nodiscard]]`** on nearly every non-void function, including private helpers. Keep it.
- **Logging:** use `SQLLITE_LOG_DEBUG/INFO/WARN/ERROR` from `include/sqllite/logger.hpp`; `initLogger()` is called once by `Repl::run`.
- **Adding SQL syntax (checklist):**
  1. Add tokens (if needed) to `TokenType`/`tokenize` in `src/parser/parser.cpp`.
  2. Add/extend a statement struct in `include/sqllite/statement.hpp` and the `Statement` variant.
  3. Add `parseX(TokenCursor&)` and a keyword branch in `parseTokens`; every ordinary branch consumes at most one semicolon then requires end-of-input.
  4. Add `executeX` to `Executor`, declare it in `include/sqllite/executor.hpp`, add the `if constexpr` branch.
  5. Touch `Database` only if storage/transaction semantics change.
- **WHERE evaluation is duplicated:** SELECT lives in `Executor::executeSelect` and handles `LIKE`; DELETE/UPDATE live in `Database::deleteRows`/`Database::updateRows` and currently have no `Like` case. Any operator or coercion change must be applied in all three places.
- **Date handling:** the parser never emits `DateValue`; date literals enter as strings and are normalized by column type via `parseDateLiteral`. Stored canonical form is `YYYY-MM-DD HH:mm:ss`; dates persist as UTC Unix seconds. `compareValues` assumes matching variant alternatives.
- **Persistence invariants:** every in-memory mutation that affects serialized output must call `save()` before returning success; persist runtime-assigned `RowId`s rather than renumbering on load; when index backfill fails, drop the whole index, not one entry.
- **Locking pattern:** lock at the top of mutating `Database` methods; wrap autocommit persistence in `FileLockGuard` and check `acquired()` before mapping failure to `"database is locked"`.
- **Lifetime/move rules:** `Connection` owns `Database` via `unique_ptr` because `Executor` stores `Database&`; `Database`'s mutex and `FileLock` are also `unique_ptr` so `Database` stays movable for `Result<Database>`. Do not replace these with by-value non-movable members.
- **API stability:** `ExecutionResult` is a retained alias of `QueryResult`; migrate callers rather than adding parallel result types.

## Important Files

| File | Why it matters |
|---|---|
| `app/sqllite_cli.cpp` | CLI entry point; opens DB and starts `Repl` |
| `src/connection.cpp` | Public `open()`/`execute()` facade; parse-error to `QueryResult` conversion |
| `src/parser/parser.cpp` | Tokenizer, grammar switch at `parseTokens`, all `parseX` functions |
| `include/sqllite/statement.hpp` | Statement variant and WHERE/assignment structs — start here for grammar changes |
| `src/executor/executor.cpp` | Dispatch, SELECT filtering/sort/pagination, error mapping |
| `src/storage/database.cpp` | Row state, transactions, index maintenance, lock flow, save/load |
| `src/storage/serializer.cpp` | Binary encoding; file-format compatibility |
| `include/sqllite/result.hpp` | `Status`/`Result<T>` contract |
| `src/btree.cpp`, `include/sqllite/btree.hpp` | Unique-index B+Tree (order 4, `Value` keys, `RowId` payloads) |
| `CMakeLists.txt` | Explicit source lists for `sqllite_core` and `sqllite_tests` |
| `tests/test_main.cpp` | Manual suite registration |
| `docs/file-format.md` | Authoritative binary layout (magic `SQLLITE_DB_BIN1`, version 1) |
| `.clangd` | Editor compile DB path and clang-tidy selection |

## Runtime/Tooling Preferences

- **Language/runtime:** C++20 only, no scripting layer. Default compiler is clang/clang++; MSVC warning flags exist but the code uses POSIX `fcntl`/`unistd`, so it is Unix-only in practice.
- **Build system:** CMake ≥ 3.20, out-of-source `build/`, single static library `sqllite_core`, executables `sqllite` and `sqllite_tests`. New `.cpp` files must be added explicitly to the relevant `add_executable`/`add_library` list.
- **Dependency management:** system spdlog via `find_package`; no vendoring, package manager, or lockfile.
- **Tests require assertions enabled:** a Release/NDEBUG build makes every test a no-op that exits 0. Use Debug.
- **No automated QA pipeline:** verify locally with `ctest`; for behavior changes also exercise the REPL.

## Testing & QA

- **Harness:** plain libc `assert()` from `<cassert>`; no macros, fixtures, or third-party framework. Each test file has `void testCase()` functions in an anonymous namespace and one externally linked `void runXTests()` at the bottom. `tests/test_main.cpp` forward-declares and calls every runner; a failed assert aborts, so CTest reports one failed test.
- **Registering a new test file (both edits required):**
  1. Add `tests/foo_tests.cpp` to the `add_executable(sqllite_tests ...)` list in `CMakeLists.txt`.
  2. Add `void runFooTests();` and `runFooTests();` in `tests/test_main.cpp`.
- **Naming:** files `<subject>_tests.cpp`; runners `run<Subject>Tests()`; cases `lowerCamelCase` describing behavior (`duplicateInsertReturnsError`, `selectOrderByDateDesc`).
- **Temp DB pattern:** `std::filesystem::temp_directory_path() / ("sqllite_<suite>_test_" + steady_clock_suffix + ".db")`; remove before open and at test end, scope connections in `{ ... }` before reopening. Concurrency tests also remove `<path>.lock`; other suites leave lock sidecars behind.
- **Coverage:** 115 cases across 8 files (btree 11, index 8, parser 23, storage 18, date 3, executor 39, concurrency 4, connection 9). Parser tests cover only success cases. There are no cross-process lock tests, crash/atomic-save tests, or coverage thresholds.
- **Verification standard:** after code changes, run `cmake --build build` and the narrowest relevant suite; because suites cannot be filtered, `./build/sqllite_tests` is the practical check. `ctest --test-dir build --output-on-failure` is the full gate. For SQL behavior, also run the REPL (`.tables`, `.indexes`, `.exit`).

## Known Gaps & Gotchas

These are verified code/doc mismatches or latent bugs. Do not silently "fix" one without updating affected tests and docs; do not treat the docs as ground truth over the code.

| Issue | Reality |
|---|---|
| Docs claim index-backed equality SELECT | `Executor::executeSelect` always calls `Database::selectAll`; every SELECT is a full scan. `lookup()` is used only for UPDATE uniqueness checks. |
| Docs say DELETE/UPDATE support one condition | Both parse multiple `AND` conditions; `docs/sql-subset.md` is correct, the README/CLAUDE overview lines are stale. |
| `LIKE` on DELETE/UPDATE | Parser accepts it, but `Database::deleteRows`/`updateRows` switch has no `Like` case, so it silently matches zero rows. |
| COMMIT failure | `commitTransaction` discards the snapshot and unlocks even when `save()` fails; retry/rollback is impossible despite design docs saying otherwise. |
| UPDATE unique collision across rows | Precheck is per-row; two rows converging on one new key can leave the first row applied before the second fails. |
| Autocommit save failure | In-memory rows/index entries are mutated before `save()`; on failure the caller sees an error but state remains changed until reopen. |
| `Database::createIndex` | Uses `indexNames().back()` to recover the new definition; with multiple indexes it may backfill the wrong index/column. |
| TEXT length | Serializer clamps `u16` length at 65535 and silently drops the rest; no validation rejects oversized text. |
| `BPlusTree::remove` | Rebuilds the tree from all leaf entries (O(n log n)), not a merge/rebalance deletion. |
| `BPlusTree::deserialize` | Inserts into the existing tree; only safe on a fresh/empty tree. |
| Stale docs | `btree.hpp` comments say text serialization (it is binary); `docs/superpowers/` and `library-productionization-design.md` describe an older feature set/format. |
| Dead API | `Database::selectByRowId` and `Database::findIndexOnColumn` have no callers; `ExecutionResult` alias exists for compatibility. |
