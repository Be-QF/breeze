# 交接简报（v0.7.12）

> 这是自动推进阶段结束时的状态快照。所有工作都在本地 git 仓库，**未推送**。

---

## 1. 现在是什么

`D:\Breeze-asm-cpp` 是一个能构建、能测试、能产出独立 exe 的小型语言工具链。

```powershell
.\build.ps1
.\breeze\breeze.exe --version      # breeze 0.7.12
.\tests\run_all.ps1                # 一次跑完五套，最后打印 ALL GREEN
```

| 套件 | 结果 |
|---|---|
| test_lang | 23 PASS / 0 FAIL |
| test_jit | 17 PASS / 6 SKIP |
| test_build | 17 PASS / 6 SKIP |
| test_flame | 28 PASS / 7 SKIP |
| test_bootstrap | PASS |

SKIP 全部是"该后端未实现该特性"，且都以明确诊断结束。

---

## 2. 这一阶段做了什么（git log）

从 `957b630` 到最新的十余个提交，v0.6 → v0.7.12：

- **原生后端**：整数/控制流 → 函数与递归 → 数组（字面量/读写/`len`/`push`）→ 字符串（字面量/变量/拼接）→ `str/upper/lower/substr/find/ord/chr/to_int` → `min/max/clamp/abs`
- **PE 写出器**：手写 PE32+、动态导入表、固定基址
- **FFI**：`extern fn ... from "dll"`，解释器与原生 exe 都可用
- **REPL**：源码语言（自动包裹 `fn main`），`:asm` 切汇编
- **文档**：ARCHITECTURE / COMPILER / BOOTSTRAP / STDLIB / RELEASE / RELEASE_NOTES + CHANGELOG
- **工程**：`tools/bench.ps1`、`tools/balance.ps1`、GitHub Actions CI

关键 bug 修复（都有记录在 CHANGELOG）：REX 位写错、`disp8` 溢出、ILT/IAT 重叠、`jmp rel32` 基准错、`lea` REX.R、索引写覆盖下标、非易失寄存器未保存。

---

## 3. 你醒来要做的两件事

### 推送

```powershell
cd D:\Breeze-asm-cpp
git push -u origin master
```

远程已配好（`https://github.com/Be-QF/breeze`）。我这台机器连 `github.com:443` 被重置（`gh api` 是通的），所以推送只能你来。

### 看 CI

`.github/workflows/ci.yml` 用 `windows-latest` + `choco install mingw`，第一次跑可能因 runner 路径差异失败一次。失败就把日志贴给我。

---

## 4. 下一步（v0.8 的入口）

**唯一的第一优先级：能存字符串的容器。**

原因：自举 stage-2（Breeze 编译自己）现在只差"符号表"——需要能存 `名字 → 位置` 的结构。当前数组元素只能是整数，所以路线是：

1. 数组元素升级为 16 字节（支持 `(ptr, len)` 字符串），或
2. 直接上 `struct`

做完这个，`mini_eval.bz` 就能扩成真正的解释器，然后进入 stage-2。

其次是：原生 `read_file`/`write_file`（FFI 到 CRT）、包管理雏形、用 Breeze 写 200 行真实工具。

---

## 5. 已知限制（如实）

- 原生后端：无文件 I/O、无闭包/函数值、无浮点、数组元素仅整数、`push` 上限 8
- FFI：仅整数参数/返回值
- 无 `try/catch`、模块、包管理、结构体
- 自举停在 stage-1

完整清单见 `docs/RELEASE_NOTES_v0.7.md` 与 `docs/RELEASE.md`。
