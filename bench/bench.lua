-- fd 的**进程内 vs CLI** 对照
local fd = require("fd")
local dir = os.getenv("FD_DIR") or "."
local n = tonumber(os.getenv("N") or "20")
local t0 = os.clock()
for i = 1, n do
    local paths = fd.find{ pattern = "\\.rs$", path = dir }
end
local t1 = os.clock()
print(string.format("in-process\t%d\t%.3f\t%.3f", n, (t1 - t0) * 1000, (t1 - t0) * 1000 / n))
