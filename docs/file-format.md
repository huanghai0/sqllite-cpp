# 文件格式

当前数据库文件格式是学习阶段的文本格式，目标是可读、易调试，不追求 SQLite 兼容。

```text
SQLLITE_DB_V1
TABLE users
COLUMN id INTEGER
COLUMN name TEXT
COLUMN created_at DATE
DATA
ROW i:1	s:alice	d:2026-05-19%2015:43:00
END_TABLE
```

## 结构

- 第一行是文件头：`SQLLITE_DB_V1`。
- 每张表以 `TABLE <name>` 开始，以 `END_TABLE` 结束。
- `COLUMN <name> <type>` 描述列定义，日期列类型为 `DATE`。
- `DATA` 之后是行数据。
- `ROW` 行使用制表符分隔字段。

## 值编码

- `i:<number>` 表示整数。
- `s:<percent-encoded-text>` 表示文本。
- `d:<percent-encoded-datetime>` 表示日期时间，内容为 `YYYY-MM-DD HH:mm:ss`。

后续实现 pager 和固定页大小后，这个文本格式会被二进制页格式替换。
