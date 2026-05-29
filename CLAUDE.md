# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Overview

`sqllite` is a C++20 SQLite clone for learning database internals. Current scope is CLI MVP: CREATE TABLE, CREATE UNIQUE INDEX, INSERT, SELECT, UPDATE, DELETE with single-condition WHERE, BEGIN/COMMIT/ROLLBACK transactions, single-file persistence, B+Tree-backed unique index lookups, concurrency protection, and an embedded `Connection` API for application-level SQL execution.

## Commands

```sh
cmake -DCMAKE_BUILD_TYPE=Debug -S . -B build   # Configure (debug mode)
cmake --build build                              # Build all targets
ctest --test-dir build                           # Run all tests
./build/sqllite demo.db                          # Run the REPL
```

### Dependencies

spdlog is required and installed via the system package manager (e.g. `sudo dnf install spdlog-devel` on Fedora).

### Logging

The project uses spdlog. Call `initLogger()` once at REPL startup. Logs go to both stderr and `logs/sqllite.log` (appended). Use `SQLLITE_LOG_DEBUG(...)` / `SQLLITE_LOG_INFO(...)` / `SQLLITE_LOG_WARN(...)` macros. The `logs/` directory is auto-created and git-ignored.

## Architecture

The codebase follows a classic database pipeline: **Parser -> Executor -> Storage**. The Parser turns SQL into a `Statement` variant, the Executor dispatches statements into storage operations, and `Database` owns catalog metadata, row storage, unique index maintenance, transaction state, and file persistence.

```
app/sqllite_cli.cpp
  └─ Repl (src/cli/repl.cpp)
       └─ Connection (src/connection.cpp)
            ├─ Parser (src/parser/parser.cpp)         → Statement
            ├─ Executor (src/executor/executor.cpp)   → QueryResult
            └─ Database (src/storage/database.cpp)
                 ├─ Catalog (src/catalog/catalog.cpp)       → table metadata
                 ├─ rows_                                   → map<table, map<RowId, Row>>
                 ├─ TransactionState                         → BEGIN snapshot / ROLLBACK restore
                 ├─ writeMutex_ / fileLock_                  → thread + process concurrency
                 ├─ save()/load()                            → text file persistence
                 └─ IndexManager (src/index.cpp)
                      └─ BPlusTree (src/btree.cpp)           → unique index storage
```

The REPL delegates all SQL execution to `Connection`, which internally owns `Parser`, `Executor`, and `Database`. Meta-commands (`.tables`, `.indexes`) bypass the parser and access `Connection::database()` directly.

### Key types

- `Statement` (`include/sqllite/statement.hpp`): variant of `CreateTableStatement`, `InsertStatement`, `SelectStatement`, `DeleteStatement`, `UpdateStatement`, `CreateIndexStatement`, `BeginTransactionStatement`, `CommitStatement`, `RollbackStatement`
- `Assignment` (`include/sqllite/statement.hpp`): column/value pair used by `UPDATE ... SET`
- `Value` (`include/sqllite/types.hpp`): variant of `int64_t`, `string`, `DateValue`
- `RowId` (`include/sqllite/types.hpp`): `uint64_t`, auto-assigned on insert, used for row lookup
- `Result<T>` / `Status` (`include/sqllite/result.hpp`): error handling pattern — `Result<T>` wraps success/failure, `Status` for void returns
- `QueryResult` (`include/sqllite/executor.hpp`): result of SQL execution with `success`, `message`, `columns`, `rows`, `affected_rows`. Alias `ExecutionResult` retained for backward compatibility.
- `Connection` (`include/sqllite/connection.hpp`): public entry point — `Connection::open(path)` factory, `execute(sql)` method, `database()` accessor for meta-operations. Uses `unique_ptr<Database>` internally to avoid dangling references on move.
- `Catalog` (`include/sqllite/catalog.hpp`): in-memory table definitions
- `Database` (`include/sqllite/database.hpp`): orchestrates catalog + row storage (`map<string, map<RowId, Row>>`) + index management, transactions, and file load/save
- `TransactionState` (`include/sqllite/database.hpp`): in-memory snapshot of rows, next row IDs, catalog, and indexes used to roll back active transactions
- `IndexManager` (`include/sqllite/index.hpp`): manages unique indexes, each backed by a `BPlusTree`
- `BPlusTree` (`include/sqllite/btree.hpp`): B+Tree data structure (default order=4), supports insert, search, contains, remove, clone, serialize/deserialize

### Write and transaction flow

- Autocommit mode: `CREATE TABLE`, `CREATE UNIQUE INDEX`, `INSERT`, `UPDATE`, and `DELETE` mutate in-memory state and call `Database::save()` immediately.
- Explicit transaction mode: `BEGIN` captures a full in-memory snapshot in `TransactionState`; writes mutate live state but skip `save()` while `inTransaction_` is true.
- `COMMIT` calls `save()` once, then clears the transaction snapshot on success.
- `ROLLBACK` restores rows, next row IDs, catalog, and indexes from the snapshot.
- Nested transactions are rejected; `COMMIT`/`ROLLBACK` without an active transaction return an error.

### Index behavior

- `CREATE UNIQUE INDEX idx_name ON table(col)` builds a B+Tree on the column. Inserting duplicate values fails with an error.
- `SELECT * FROM table WHERE col = value` uses the index when a unique index exists on `col`; otherwise falls back to full table scan.
- Non-equality operators (`!=`, `<`, `<=`, `>`, `>=`) always use full table scan.
- `DELETE FROM ... [WHERE col op value]` removes rows. Without WHERE, all rows are deleted. With WHERE, only matching rows are removed. Index entries are cleaned up automatically.
- `UPDATE ... SET col = value [, ...] [WHERE col op value]` updates matching rows. It validates assignment types and keeps unique index entries in sync. Updating a unique indexed column to an existing value fails without changing stored rows.

### Concurrency

- All write operations are protected by a `std::mutex` (in-process thread safety) and a POSIX `fcntl` advisory file lock (cross-process mutual exclusion).
- In auto-commit mode, each write acquires and releases the file lock per-operation.
- In explicit transaction mode, `BEGIN` acquires the file lock which is held until `COMMIT` or `ROLLBACK`.
- `Database::open()` does not acquire any lock — reads operate on in-memory data without locking.
- A second writer that cannot acquire the file lock receives a "database is locked" error.

### Data types

- `INT` / `INTEGER`: 64-bit signed integer.
- `TEXT`: single-quoted UTF-8, escape `'` as `''`.
- `DATE` / `DATETIME`: stored as `YYYY-MM-DD HH:mm:ss`; accepts `YYYY-MM-DD` on insert (auto-fills to `00:00:00`).

### Storage format

Current format is a human-readable text file (`docs/file-format.md`): header `SQLLITE_DB_V1`, then TABLE/COLUMN/INDEX/DATA/ROW blocks with type-prefixed values (`i:`, `s:`, `d:`, `r:` for rowid). `save()` writes a temporary file, fsyncs it, renames it over the database file, and best-effort fsyncs the parent directory. The text format will be replaced by binary pages when a pager is implemented.

### SQL subset

Supported: `CREATE TABLE`, `CREATE UNIQUE INDEX`, `INSERT INTO ... VALUES`, `SELECT * FROM ... [WHERE col op value] [AND ...] [ORDER BY col [ASC|DESC]] [LIMIT n] [OFFSET n]`, `UPDATE ... SET col = value [, ...] [WHERE col op value]`, `DELETE FROM ... [WHERE col op value]`, `BEGIN`, `COMMIT`, and `ROLLBACK`. WHERE supports single conditions or AND-combined conditions (`=`, `!=`, `<`, `<=`, `>`, `>=`, `LIKE` with `%` wildcard). SELECT supports in-memory sorting and pagination. Not yet supported: `OR`, projections, expressions (including `UPDATE count = count - 1`), non-unique indexes, multi-column indexes, and `DROP INDEX`. See `docs/sql-subset.md` for details.

## Testing

Tests are in `tests/` with a custom harness (no external framework). `test_main.cpp` dispatches to per-file test functions. New test files must be added to both `CMakeLists.txt` and `test_main.cpp`.

Test files: `btree_tests.cpp`, `connection_tests.cpp`, `concurrency_tests.cpp`, `date_tests.cpp`, `executor_tests.cpp`, `index_tests.cpp`, `parser_tests.cpp`, `storage_tests.cpp`.

To run a single test file, rebuild only the test binary and run it directly:

```sh
cmake --build build --target sqllite_tests
./build/sqllite_tests  # runs all tests
```

## Directory structure

| Path | Purpose |
|---|---|
| `include/sqllite/` | Public headers (types, parser, executor, catalog, database, repl, result, btree, index, logger, connection) |
| `src/` | Implementation files organized by module (parser, executor, catalog, storage, cli, btree, index) |
| `app/` | CLI entry point |
| `tests/` | Unit tests (parser, executor, storage, date, btree, index, connection, concurrency) |
| `docs/` | File format, SQL subset, and productionization design documentation |
| `cmake/` | Build configuration |
| `.vscode/` | VSCode debug configurations (launch.json, tasks.json) |
