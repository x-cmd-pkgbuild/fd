-- fd 的 **duckdb 测试**
LOAD './out/duckdb/fd.duckdb_extension';
SELECT fd_find('\.rs$', 'test/fixture');
