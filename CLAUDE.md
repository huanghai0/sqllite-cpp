# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Overview

`sqllite` is a C++20 SQLite clone for learning database internals. Current scope is CLI MVP: CREATE TABLE, CREATE UNIQUE INDEX, INSERT, SELECT, DELETE with single-condition WHERE, single-file persistence, and B+Tree-backed unique index lookups.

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

The codebase follows a classic database pipeline: **Parser -> Executor -> Storage**, with a Catalog for metadata and an IndexManager for B+Tree indexes.

```
app/sqllite_cli.cpp
  └─ Repl (src/cli/repl.cpp)
       ├─ Parser (src/parser/parser.cpp)         → Statement
       ├─ Executor (src/executor/executor.cpp)   → ExecutionResult
       └─ Database (src/storage/database.cpp)    → Catalog + rows + IndexManager
                                                      ├─ BPlusTree (src/btree.cpp)
                                                      └─ IndexManager (src/index.cpp)
```

### Key types

- `Statement` (`include/sqllite/statement.hpp`): variant of `CreateTableStatement`, `InsertStatement`, `SelectStatement`, `DeleteStatement`, `CreateIndexStatement`
- `Value` (`include/sqllite/types.hpp`): variant of `int64_t`, `string`, `DateValue`
- `RowId` (`include/sqllite/types.hpp`): `uint64_t`, auto-assigned on insert, used for row lookup
- `Result<T>` / `Status` (`include/sqllite/result.hpp`): error handling pattern — `Result<T>` wraps success/failure, `Status` for void returns
- `Catalog` (`include/sqllite/catalog.hpp`): in-memory table definitions
- `Database` (`include/sqllite/database.hpp`): orchestrates catalog + row storage (`map<string, map<RowId, Row>>`) + index management, handles file load/save
- `IndexManager` (`include/sqllite/index.hpp`): manages unique indexes, each backed by a `BPlusTree`
- `BPlusTree` (`include/sqllite/btree.hpp`): B+Tree data structure (default order=4), supports insert, search, contains, serialize/deserialize

### Index behavior

- `CREATE UNIQUE INDEX idx_name ON table(col)` builds a B+Tree on the column. Inserting duplicate values fails with an error.
- `SELECT * FROM table WHERE col = value` uses the index when a unique index exists on `col`; otherwise falls back to full table scan.
- Non-equality operators (`!=`, `<`, `<=`, `>`, `>=`) always use full table scan.
- `DELETE FROM ... [WHERE col op value]` removes rows. Without WHERE, all rows are deleted. With WHERE, only matching rows are removed. Index entries are cleaned up automatically.

### Data types

- `INT` / `INTEGER`: 64-bit signed integer.
- `TEXT`: single-quoted UTF-8, escape `'` as `''`.
- `DATE` / `DATETIME`: stored as `YYYY-MM-DD HH:mm:ss`; accepts `YYYY-MM-DD` on insert (auto-fills to `00:00:00`).

### Storage format

Current format is a human-readable text file (`docs/file-format.md`): header `SQLLITE_DB_V1`, then TABLE/COLUMN/INDEX/DATA/ROW blocks with type-prefixed values (`i:`, `s:`, `d:`, `r:` for rowid). Will be replaced by binary pages when a pager is implemented.

### SQL subset

Supported: `CREATE TABLE`, `CREATE UNIQUE INDEX`, `INSERT INTO ... VALUES`, `SELECT * FROM ... [WHERE col op value]`, `DELETE FROM ... [WHERE col op value]`. WHERE supports single conditions only (`=`, `!=`, `<`, `<=`, `>`, `>=`). Not yet supported: `AND`/`OR`, projections, expressions, non-unique indexes, multi-column indexes, `DROP INDEX`, `UPDATE`, transactions, concurrency. See `docs/sql-subset.md` for details.

## Testing

Tests are in `tests/` with a custom harness (no external framework). `test_main.cpp` dispatches to per-file test functions. New test files must be added to both `CMakeLists.txt` and `test_main.cpp`.

To run a single test file, rebuild only the test binary and run it directly:

```sh
cmake --build build --target sqllite_tests
./build/sqllite_tests  # runs all tests
```

## Directory structure

| Path | Purpose |
|---|---|
| `include/sqllite/` | Public headers (types, parser, executor, catalog, database, repl, result, btree, index, logger) |
| `src/` | Implementation files organized by module (parser, executor, catalog, storage, cli, btree, index) |
| `app/` | CLI entry point |
| `tests/` | Unit tests (parser, executor, storage, date, btree, index) |
| `docs/` | File format and SQL subset documentation |
| `cmake/` | Build configuration |
| `.vscode/` | VSCode debug configurations (launch.json, tasks.json) |
