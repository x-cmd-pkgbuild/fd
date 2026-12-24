-- fd 的 **sqlite 测试**（每个 target 一份测试）
-- 用法：python3 tests/run.sh（macOS 的系统 sqlite3 关了 load_extension ⇒ 走 python 的 sqlite3 模块）

.load ./out/sqlite/fd.so

-- ① 找 .rs 文件 ⇒ JSON 数组
SELECT fd_find('\.rs$', 'tests/fixture');

-- ② 条数
SELECT fd_find_count('\.rs$', 'tests/fixture');

-- ③ 找不到 ⇒ 空数组
SELECT fd_find('\.nothing$', 'tests/fixture');
