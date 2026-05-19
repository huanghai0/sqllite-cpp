# SQL 子集

第一阶段只支持最小 SQL 子集，用于验证解析、执行、存储的闭环。

## 支持语句

```sql
CREATE TABLE table_name (column_name INT, other_column TEXT, created_at DATE);
INSERT INTO table_name VALUES (1, 'text value', '2026-05-19 15:43:00');
SELECT * FROM table_name;
SELECT * FROM table_name WHERE column_name >= 1;
```

## 类型

- `INT` / `INTEGER`：64 位有符号整数。
- `TEXT`：单引号包裹的 UTF-8 文本，字符串中的单引号使用 `''` 转义。
- `DATE` / `DATETIME`：日期时间，统一存储为 `YYYY-MM-DD HH:mm:ss`；插入时也接受 `YYYY-MM-DD`，会自动补全为 `YYYY-MM-DD 00:00:00`。

## 限制

- `WHERE` 仅支持单个条件，比较符支持 `=`、`!=`、`<`、`<=`、`>`、`>=`。
- 暂不支持 `AND`、`OR`、投影列、表达式、索引、事务和并发。
- 表名和列名仅支持字母、数字和下划线，且不能以数字开头。
- `INSERT` 必须一次提供所有列的值，且值类型需要与列类型一致。
