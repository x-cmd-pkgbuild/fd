// fd 的 **node 测试**
const m = { exports: {} };
process.dlopen(m, process.argv[2]);
const fd = m.exports;
const paths = fd.find({ pattern: "\\.rs$", path: process.argv[3] });
if (!Array.isArray(paths) || paths.length < 1) { console.error("FAIL 没找到"); process.exit(1); }
console.log("ok   node: fd.find ⇒ " + paths.length + " 条");
