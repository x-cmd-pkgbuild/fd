-- fd 的 **duckdb 测试**
LOAD './out/duckdb/fd.duckdb_extension';
SELECT fd_find('\.rs$', '1.0.0-dev/test/fixture');
