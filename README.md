# Breeze

> 用中文写代码，编译成独立 exe，还能自己编译自己。

[![ci](https://github.com/Be-QF/breeze/actions/workflows/ci.yml/badge.svg)](https://github.com/Be-QF/breeze/actions/workflows/ci.yml)

Breeze 是一门从零写起的小型语言：源码前端、字节码虚拟机、手写的 x86-64 机器码后端、
还有自己的 PE 写出器。**不接 LLVM，不调外部汇编器和链接器**，工具链只依赖 C++17 标准库与 Win32。

---

## 自带 IDE

不想敲命令行？reeze_ide.exe 是一个 500 KB 的单文件编辑器：语法高亮、F5 直接运行、输出在下方。

![Breeze IDE](docs/ide-screenshot.png)

`powershell
.\tools\build_ide.ps1      # 构建 IDE（和 breeze.exe 放同一目录）
.\breeze\breeze_ide.exe
`

## 30 秒上手

```powershell
git clone https://github.com/Be-QF/breeze
cd breeze
.\build.ps1

.\breeze\breeze.exe
```

```
Breeze REPL  (source language)
bz> print(1 + 2);
3
bz> print("中文也行" + "，" + "真的");
中文也行，真的
bz> exit
```

一行代码都不用编译，先感受一下。

---

## 它能做什么

### 1. 中文写代码（关键字是别名，中英可混写）

```breeze
函数 求和(甲, 乙) {
    返回 甲 + 乙;
}

函数 main() {
    让 结果 = 求和(3, 4);
    打印(结果);              // 7
    如果 (结果 > 5) {
        打印("挺大的");
    } 否则 {
        打印("还行");
    }
    let mixed = 求和(10, 20);   // 中英混写没问题
    print(mixed);               // 30
}
```

### 2. 编译成独立 exe

```breeze
extern fn labs(x) from "msvcrt.dll";

fn fib(n) {
    if (n < 2) { return n; }
    return fib(n - 1) + fib(n - 2);
}

fn main() {
    print("fib(20) = " + str(fib(20)));
    print("|labs|  = " + str(labs(0 - 42)));
}
```

```powershell
.\breeze\breeze.exe build demo.bz
.\demo.exe
```

```
fib(20) = 6765
|labs|  = 42
```

`demo.exe` 不依赖 Breeze、不依赖 gcc、不依赖任何运行时——双击就能跑。

### 3. 自己处理自己（自举 stage-1）

`examples/lang/bootstrap/mini_eval.bz` 是一个**用 Breeze 写的编译器**：它自己完成
词法分析、递归下降语法分析、求值，然后打印结果。

```powershell
.\breeze\breeze.exe eval .\examples\lang\bootstrap\mini_eval.bz
```

```
mini_eval (stage-1, written in Breeze)
7
15
14
9
7
```

---

## 为什么又造一门语言？

因为想搞清楚三件事，而且不相信"必须选一个"：

1. **编译能不能像 C 一样快？** —— 不做宏、不做模板、不做头文件，单遍前端 + 直接出机器码。
2. **运行能不能像 Rust 一样快？** —— 没有 GC、没有解释器派发、没有装箱，手写 x86-64。
3. **写起来能不能像 Python 一样轻松？** —— REPL、动态值、一行起跑、中文关键字。

现在的答案是：**能，但还在路上**。下面的数据不是 PPT，是 `tools/bench.ps1` 跑出来的。

---

## 实测数据（Windows x64，对比 MinGW gcc 11.4 -O2）

| 指标 | Breeze | 对比 |
|---|---|---|
| 冷启动 `--version` | **15.6 ms** | — |
| 前端解析 10,004 行 | **82.3 ms** | **121,573 行/秒** |
| Flame JIT 循环 6553 万次 | **32.6 ms** | gcc 33.3 ms → **0.98×** |
| `fib(30)`（jit，含编译） | 145 ms | gcc 仅运行 122 ms → 1.19× |
| 1000 万次累加（build 出的 exe） | 146 ms | gcc 137 ms → 1.06× |

自己复现：

```powershell
.\tools\bench.ps1
```

---

## 亮点一览

| 能力 | 状态 |
|---|---|
| 源码语言：变量 / 函数 / 递归 / 闭包 / 默认参数 / 数组 / 字符串 / `break`·`continue` | ✅ |
| 中文关键字别名 + UTF-8 标识符 + 全角标点 | ✅ |
| 参考解释器 `breeze eval`（语义唯一真相） | ✅ |
| 原生后端 `breeze jit`（AST → x86-64，直接跑） | ✅ |
| 独立 exe `breeze build`（自写 PE32+，动态导入表） | ✅ |
| FFI `extern fn ... from "dll"`（解释器 + exe 都行） | ✅ |
| 字节码层 Flame JIT（16 位语义、内存、控制流） | ✅ |
| 自举 stage-1（Breeze 写的前端处理 Breeze 源码） | ✅ |
| REPL（源码语言，`:asm` 切汇编） | ✅ |
| 文件 I/O / 嵌入 API / 包管理 | ⛔ 未做 |

---

## 命令一览

| 命令 | 作用 |
|---|---|
| `breeze` | 进 REPL（源码语言） |
| `breeze eval <file.bz>` | 跑参考解释器（语义真相） |
| `breeze jit <file.bz>` | 编译成 x86-64 并立即执行 |
| `breeze build <file.bz>` | 产出独立 `.exe` |
| `breeze ast <file.bz>` | 打印语法树 |
| `breeze run <file.bz>` | 跑字节码方言 |
| `breeze flame <file.bz>` | 字节码 JIT |
| `breeze asm` / `dis` / `compile` | 汇编 / 反汇编 / 转译 C++ |

退出码：`0` 成功 · `1` 用法错误 · `2` 源码或文件错误 · `3` 执行错误。

---

## 它是怎么做的

```
                    ┌──────────────┐
   源码 .bz   ────▶ │ lexer/parser │ ──▶ AST
                    └──────┬───────┘
                           │
        ┌──────────────────┼──────────────────┐
        ▼                  ▼                  ▼
  ┌───────────┐     ┌─────────────┐    ┌──────────────┐
  │ 解释器    │     │ x64 后端    │    │ 字节码层     │
  │ (eval)    │     │ (jit/build) │    │ (run/flame)  │
  └───────────┘     └──────┬──────┘    └──────────────┘
                           ▼
                    ┌─────────────┐
                    │ PE32+ 写出器│ ──▶ 独立 exe
                    └─────────────┘
```

三条执行路径的输出必须**逐字节一致**，由 `tests/` 强制。

---

## 测试

```powershell
.\tests\run_all.ps1
```

```
breeze : breeze 0.7.12

test_lang        PASS=24  SKIP=0  FAIL=0
test_jit         PASS=17  SKIP=7  FAIL=0
test_build       PASS=17  SKIP=7  FAIL=0
test_flame       PASS=28  SKIP=7  FAIL=0
test_bootstrap   PASS

ALL GREEN
```

---

## 已知限制（如实写，不藏）

- **文件 I/O**（`read_file` / `write_file`）只有解释器实现
- **原生数组**元素只能是整数；字符串数组只有解释器支持
- **闭包/函数值**只有解释器支持
- 没有浮点数、没有结构体、没有 `try/catch`、没有包管理
- FFI 只有整数参数/返回值
- 自举停在 stage-1

完整清单见 [docs/RELEASE_NOTES_v0.7.md](docs/RELEASE_NOTES_v0.7.md)。

---

## 路线

| 版本 | 目标 |
|---|---|
| 0.7 ✅ | 原生后端、PE 写出器、FFI、字符串/数组标准库、自举 stage-1 |
| 0.8 | 能存字符串的容器（结构体/字符串数组）→ 解锁自举 stage-2 |
| 0.9 | 自举 stage-2：Breeze 编译 Breeze |
| 1.0 | 语言规范与 ABI 冻结 |

---

## 文档

- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) — 语言层取舍（抄谁、不抄谁）
- [docs/COMPILER.md](docs/COMPILER.md) — 编译器路线（为什么不接 LLVM）
- [docs/BOOTSTRAP.md](docs/BOOTSTRAP.md) — 自举三级定义与当前卡点
- [docs/STDLIB.md](docs/STDLIB.md) — 标准库参考（含两种后端支持状态）
- [docs/RELEASE.md](docs/RELEASE.md) — 发布前检查清单
- [CHANGELOG.md](CHANGELOG.md) — 逐版本变更

---

## 参与

- 发现 bug：开 issue，附上 `breeze --version` 和最小复现代码
- 想加特性：先看 `docs/COMPILER.md` 的取舍原则——"便宜且确定有效"才进主线
- 提交代码：跑通 `.\tests\run_all.ps1` 再提 PR

---

## 许可

MIT，见 [LICENSE](LICENSE)。
