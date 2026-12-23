-- fd 的 **Lua 测试**（每个 target 一份测试）
-- 用法：lua tests/lua_fd.lua
local fd = require("fd")

local function eq(a, b, what)
    if a ~= b then
        io.stderr:write("FAIL " .. what .. ": " .. tostring(a) .. " ~= " .. tostring(b) .. "\n")
        os.exit(1)
    end
    print("ok   " .. what)
end

-- ① 按正则找 .rs
local rs = fd.find{ pattern = "\\.rs$", path = "tests/fixture" }
eq(#rs, 1, "找到 1 个 .rs")
eq(rs[1]:match("b%.rs$") ~= nil, true, "命中 b.rs")

-- ② 全找
local all = fd.find{ path = "tests/fixture" }
eq(#all >= 2, true, "至少找到 2 个")

-- ③ 按扩展名
local only_rs = fd.find{ pattern = ".", path = "tests/fixture", ext = "rs" }
eq(#only_rs, 1, "按 ext 过滤只剩 1 个")

-- ④ 按类型（只要文件）
local files = fd.find{ pattern = ".", path = "tests/fixture", type = "f" }
eq(#files >= 2, true, "type=f 只要文件")

-- ⑤ 原始串（NUL 分隔）
local raw = fd.find_raw{ pattern = "\\.rs$", path = "tests/fixture" }
eq(type(raw), "string", "find_raw 返回字符串")
eq(#raw > 0, true, "find_raw 非空")

print("all lua tests passed")
