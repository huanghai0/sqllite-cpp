---
name: bug-fix-lessons
description: Lessons learned from bugs in sqllite project — apply to future design decisions
metadata:
  type: feedback
---

**Context-loss when iterating maps**: If a map's key carries semantic meaning (e.g., RowId), never discard it by iterating `second` only or calling `selectAll()` that returns values without keys. Keep `std::pair<Key, Value>` through the pipeline. **Why:** `createIndex()` used `selectAll()` which returned `vector<Row>`, losing RowId, so all index entries pointed to row 0.

**Mutation without persistence**: Any in-memory mutation that affects serialized output must call `save()` before returning `Status::ok()`. No exception — write ≠ persist. **Why:** `createIndex()` returned `Status::ok()` without `save()`, so index vanished on restart.

**Persist identity values**: When runtime-assigned identifiers are used as foreign references (rowId referenced by index B+Tree), they must be serialized with the data they identify. Reload must restore the same IDs, not reassign them sequentially. **Why:** rowId was never written to file; reload renumbered 1..N, so indexes pointed at wrong rows after any deletion.

**Rollback partial mutations**: If an operation creates infrastructure first (definition + data structure) then fills data, any failure during fill must drop the entire infrastructure — not just the offending entry. The simplest rollback is: **delete the whole thing**. **Why:** createIndex failure during backfill left a phantom index in memory.

**Split status is not abort status**: In tree operations, distinguish between "child split succeeded, promote key to parent" and "duplicate found, abort everything". A blanket `if (status != Ok) return` conflates these two opposite meanings and kills the promoted-key insertion. **Why:** B+Tree internal node split returned early, promoted key never inserted into parent.