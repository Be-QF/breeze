# Breeze

**编译像 C 一样快，运行像 Rust 一样快，扩展像 Python 一样容易。**

Breeze 是一门自举的小型语言，自带工具链：源码语言 + 字节码层 + 手写 x86-64 机器码后端（Flame JIT + 原生后端）。
不依赖 LLVM，不依赖外部汇编器/链接器，工具链本身只用 C++17 标准库与 Win32。

---

## 现在是什么状态（v0.6.0）

| 能力 | 状态 |
|---|---|
| 源码语言（表达式 / 变量 / 函数 / if / while / return / print / 字符串拼接） | ✅ 可用 |
| 文本与文件（`len` / `s[i]` / `chr` / `read_file` / 全局 `let`） | ✅ 可用 |
| 函数高级特性（函数值 / 高阶函数 / 闭包 / 默认参数 / break / continue） | ✅ 可用 |
| 数组（字面量 / 下标读写 / `len` / `push` / 作函数参数） | ✅ 可用（原生后端同样支持） |
| 字符串标准库（`upper` / `lower` / `substr` / `find` / `len` / `ord` / `chr`） | ✅ 可用 |
| 中文源码（关键字别名 / UTF-8 标识符 / 全角标点，可与英文混写） | ✅ 可用 |
| **自举 stage-1**：Breeze 写的编译器处理 Breeze 源码 | ✅ **已跑通** |
| **原生 x86-64 后端** `breeze jit`（函数/递归/控制流/字符串/拼接） | ✅ 可用（部分） |
| **原生 EXE 直出**（自写 PE 写出器，`breeze build`，不经过 gcc/链接器） | ✅ 可用（部分） |
| FFI（`extern fn ... from "dll"`，整数参数） | ✅ 解释器与原生 exe 均可用 |
| 嵌入 / 模块 / 包管理 | ⛔ v0.7+ |
| 标准库 | ⛔ v0.8 |

> 诚实版结论：现在它是一台**可嵌入的脚本引擎 + 已验证的原生码链路 + 跑通的自举 stage-1**，还不是"又一个 Rust"。

---

## 快速开始

```powershell
# 构建（需要 g++：MinGW-w64 或 RedPanda-CPP 自带）
.\build.ps1

# 版本 / 帮助
.\breeze\breeze.exe --version
.\breeze\breeze.exe --help

# 跑源码语言
.\breeze\breeze.exe               # 进入 REPL，直接敲 print(1 + 2);

.\breeze\breeze.exe eval .\examples\lang\hello.bz
.\breeze\breeze.exe eval .\examples\lang\fib.bz
.\breeze\breeze.exe eval .\examples\lang\fizzbuzz.bz
.\breeze\breeze.exe eval .\examples\lang\array.bz

# 中文源码（关键字是别名，中英可混写）
.\breeze\breeze.exe eval .\examples\lang\zh.bz

# 原生后端（源码直接编译成 x86-64，不经字节码）
.\breeze\breeze.exe jit .\examples\lang\int_basics.bz
.\breeze\breeze.exe jit .\examples\lang\fib.bz          # 递归也能编译成原生码
.\breeze\breeze.exe build .\examples\bench\fib30.bz      # 产出独立 .exe，双击即跑
.\examples\bench\fib30.exe

# 自举演示：mini_eval.bz 是 Breeze 写的编译器，解析并求值 Breeze 源码
.\breeze\breeze.exe eval .\examples\lang\bootstrap\mini_eval.bz

# 看语法树
.\breeze\breeze.exe ast .\examples\lang\hello.bz

# 字节码层：解释 vs 手搓机器码（输出必须逐字节一致）
.\breeze\breeze.exe run   .\examples\flame_print.bz
.\breeze\breeze.exe flame .\examples\flame_print.bz

# 测试与基准
.\tests\run_all.ps1         # 一次跑完下面五套

.\tests\test_flame.ps1      # run / flame 双模式逐字节对比（28 PASS）
.\tests\test_lang.ps1       # 源码语言 golden（15 PASS）
.\tests\test_bootstrap.ps1  # 自举 stage-1 golden（PASS）
.\tests\test_jit.ps1        # jit 输出必须等于 eval（17 PASS / 6 SKIP）
.\tests\test_build.ps1      # build 出的 exe 输出必须等于 eval（10 PASS / 5 SKIP）
.\tools\bench.ps1           # 启动 / 前端解析 / 原生码 vs gcc -O2
```

### 写一个程序

```breeze
fn fib(n) {
    if (n < 2) {
        return n;
    }
    return fib(n - 1) + fib(n - 2);
}

fn main() {
    let i = 0;
    while (i <= 10) {
        print(fib(i));
        i = i + 1;
    }
}
```

```
$ breeze eval fib.bz
0
1
1
2
3
5
8
13
21
34
55
```

---

## 实测数据（本机）

| 指标 | 数值 |
|---|---|
| 冷启动（`--version`） | 21.7 ms（含 PowerShell 调用开销） |
| 前端解析 10,004 行 | 88 ms（**90,706 行/秒**） |
| 参考解释器同文件 | 43.4 ms |
| **Flame 原生循环 6553 万次迭代** | **41.6 ms** |
| gcc -O2 等价循环 | 43.5 ms |
| **Flame / gcc** | **0.96×** |
| **jit 原生码（1000 万次累加，含解析+代码生成+运行）** | **136.7 ms** |
| gcc -O2 同程序（仅运行） | 118.0 ms |
| **jit / gcc（含编译开销，1000 万次循环）** | **1.16×** |
| **jit fib(30)（含解析+代码生成）** | **145.0 ms** |
| gcc -O2 fib(30)（仅运行） | 122.2 ms |
| **jit / gcc（fib 递归）** | **1.19×** |
| **build 出的独立 exe（1000 万次循环）** | **145.7 ms** |
| gcc -O2 同程序 | 137.3 ms |
| **exe / gcc** | **1.06×** |

循环体只有 `sum += i; i++`。这不是"能跑"，这是**手写机器码追上了 C 的 -O2**——而且 jit 那份还包含解析和代码生成。

---

## 命令一览

| 命令 | 作用 | 退出码 |
|---|---|---|
| `breeze` | 进入 REPL（源码语言；`:asm` 切汇编） | 0 |
| `breeze eval <file.bz>` | 跑源码语言（参考解释器，语义真相） | 0 / 2 / 3 |
| `breeze jit <file.bz>` | 源码 → x86-64 机器码并执行（函数/递归/控制流） | 0 / 3 |
| `breeze build <file.bz>` | 源码 → **独立 .exe**（自写 PE32+ 写出器，无外部链接器） | 0 / 3 |
| `breeze ast <file.bz>` | 打印语法树 | 0 / 2 |
| `breeze run <file.bz>` | 跑字节码方言（语义真相） | 0 / 2 |
| `breeze flame <file.bz>` | 字节码 JIT 生成 x86-64 并执行 | 0 / 3 |
| `breeze asm <file.bz>` | 汇编为 `.bin` | 0 / 2 |
| `breeze dis <file.bin>` | 反汇编 | 0 / 2 |
| `breeze compile <file.bz>` | 转译 C++（过渡方案） | 0 / 2 |

退出码：`0` 成功 · `1` 用法错误 · `2` 源码/文件错误 · `3` 执行错误。

---

## 目录结构

```
include/breeze/     公开头文件（ast / lexer / parser / interp / commands / version）
src/                实现（lexer, parser, interp, flame, codegen, codegen_x64, cli, repl, main）
examples/lang/      源码语言示例（含 array / hof / closure / zh / bootstrap）
examples/           字节码方言与 Flame 用例
examples/bench/     基准（含等价 C 版本）
tests/              回归（flame / lang / bootstrap / jit）
tools/              基准脚本
docs/               架构、编译器、自举、函数能力、ADR 决策记录
```

---

## 设计取舍

- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)：语言层取舍——抄谁、不抄谁、内存安全怎么在不写借用检查器的前提下成立。
- [docs/COMPILER.md](docs/COMPILER.md)：编译器层取舍——为什么不接 LLVM、为什么自己写 PE、优化只做"便宜"的。
- [docs/BOOTSTRAP.md](docs/BOOTSTRAP.md)：自举三级定义、stage-1 实证、stage-2 还差什么。
- [docs/FUNCTIONS.md](docs/FUNCTIONS.md)：函数能力与 Python 的逐项对照。
- [docs/ADR-002-i18n-vs-ffi.md](docs/ADR-002-i18n-vs-ffi.md)：中文代码与多语言导入的决策记录。
- [docs/HANDOFF.md](docs/HANDOFF.md)：状态快照与下一步入口。
- [docs/RELEASE.md](docs/RELEASE.md)：发布前检查清单。
- [docs/STDLIB.md](docs/STDLIB.md)：标准库参考（含两种后端支持状态）。
- [CHANGELOG.md](CHANGELOG.md)：逐版本变更记录与实测数据。

三句话概括：

1. **执行模型抄 Rust**（原生码、无 GC、值语义），**编译模型抄 C/Go**（单遍、无宏、无头文件），**交互模型抄 Python**（REPL、可嵌入、可扩展）。
2. **LLVM 不用**：它会把"编译快、零依赖、可自举"三条同时击穿。
3. **诊断与退出码是产品合同**，不是附赠品。

---

## 路线

| 版本 | 目标 | 验收 |
|---|---|---|
| 0.5 ✅ | 源码层 AST + 参考解释器；Flame 覆盖控制流/内存/算术；**自举 stage-1**；数组；函数值/闭包/默认参数；中文源码 | flame 28 PASS / lang 12 PASS / jit 5 PASS / build 5 PASS / bootstrap PASS |
| 0.6 进行中 | x64 直出：整数/控制流/函数/递归 ✅ → **自写 PE 写出器** ✅ → 字符串、数组 | jit/exe/eval 逐字节一致；≤ 1.2× gcc |
| 0.7 | FFI（C ABI）+ 嵌入 API + 模块/增量编译 | 嵌入样例 ≤ 30 行；增量 < 10 ms |
| 0.8 | 标准库 + 包管理 + Python 扩展 | 用 Breeze 写 200 行真实工具 |
| 0.9 | 自举：Breeze 写自己的前端 | 自举产物与原实现逐字节等价 |
| 1.0 | 语言规范与 ABI 冻结 | 向后兼容承诺 |

---

## 许可

MIT，见 [LICENSE](LICENSE)。
