# fd 的 **python 测试**
import sys
import fd

paths = fd.find(r"\.rs$", sys.argv[1])
assert len(paths) >= 1, paths
print("ok   python: fd.find ⇒ %d 条" % len(paths))
assert fd.find_count(r"\.rs$", sys.argv[1]) >= 1
print("ok   python: fd.find_count")
