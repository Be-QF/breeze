# Breeze v0.7.12 发布说明

> 一个小型自举语言工具链：源码前端 + 字节码 VM + 手写 x86-64 后端 + 自写 PE 写出器。
> 不接 LLVM，不依赖外部汇编器/链接器。

---

## 这一版能做什么

**写一段 Breeze，编译成独立 exe，双击就能跑。**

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

---

## 亮点

| 能力 | 状态 |
|---|---|
| 源码语言（表达式/变量/函数/递归/闭包/默认参数/数组/字符串/break/continue） | ✅ |
| 参考解释器 `breeze eval`（语义唯一真相） | ✅ |
| 原生后端 `breeze jit`（AST → x86-64，直接执行） | ✅ |
| 独立 exe `breeze build`（自写 PE32+ 写出器，动态导入表） | ✅ |
| FFI `extern fn ... from "dll"`（整数参数，解释器 + 原生） | ✅ |
| 字节码层 Flame JIT（16 位语义、内存、控制流） | ✅ |
| 自举 stage-1（Breeze 写的前端处理 Breeze 源码） | ✅ |
| 中文关键字别名 + UTF-8 标识符 | ✅ |
| REPL（源码语言，`:asm` 切汇编） | ✅ |

---

## 实测数据（Windows x64，MinGW g++ 11.4 -O2 基准）

| 指标 | 数值 |
|---|---|
| 冷启动 `--version` | 15.6 ms |
| 前端解析 10,004 行 | **82.3 ms（121,573 行/秒）** |
| 参考解释器同文件 | 39.2 ms |
| Flame 原生循环 6553 万次 | **32.6 ms** |
| gcc -O2 等价循环 | 33.3 ms |
| **Flame / gcc** | **0.98×** |
| jit 编译 + 跑完 1000 万次累加 | 145 ms（含编译，gcc 仅运行 137 ms） |
| `fib(30)` jit（含编译） | 145 ms（gcc 仅运行 122 ms，1.19×） |

---

## 测试矩阵

| 套件 | 结果 |
|---|---|
| `tests/test_lang.ps1` | **23 PASS / 0 FAIL** |
| `tests/test_jit.ps1` | **17 PASS / 6 SKIP / 0 FAIL** |
| `tests/test_build.ps1` | **17 PASS / 6 SKIP / 0 FAIL** |
| `tests/test_flame.ps1` | **28 PASS / 7 SKIP / 0 FAIL** |
| `tests/test_bootstrap.ps1` | **PASS**（stage-1） |

SKIP 全部是"该后端尚未实现某特性"，且每次都以明确诊断结束，不会静默出错。

---

## 已知限制（如实列出）

- **文件 I/O**（`read_file` / `write_file`）只有解释器实现，原生后端未接
- **原生数组**元素只能是整数；`push` 上限 8；字符串元素与嵌套数组未支持
- **闭包与函数值**只有解释器实现
- **浮点数**没有（只有 i64）
- **FFI** 仅整数参数/返回值，无指针与字符串跨界
- **无**包管理器、模块系统、`try/catch`、结构体
- **自举**停在 stage-1；stage-2 卡在"能存字符串的容器"（结构体或字符串元素数组）

---

## 快速开始

```powershell
git clone https://github.com/Be-QF/breeze
cd breeze
.\build.ps1
.\breeze\breeze.exe --version
.\breeze\breeze.exe eval  .\examples\lang\fib.bz
.\breeze\breeze.exe build .\examples\bench\fib30.bz
.\tests\test_lang.ps1
```

依赖：Windows x64 + MinGW-w64（或 RedPanda-CPP 自带的 g++）。工具链本身只用 C++17 标准库与 Win32。

---

## 文档

- [README.md](../README.md) — 产品门面与命令表
- [docs/ARCHITECTURE.md](ARCHITECTURE.md) — 语言层取舍（抄谁、不抄谁）
- [docs/COMPILER.md](COMPILER.md) — 编译器路线（为什么不接 LLVM、为什么自己写 PE）
- [docs/BOOTSTRAP.md](BOOTSTRAP.md) — 自举三级定义与当前卡点
- [docs/STDLIB.md](STDLIB.md) — 标准库参考（含两种后端支持状态）
- [docs/RELEASE.md](RELEASE.md) — 发布前检查清单
- [CHANGELOG.md](../CHANGELOG.md) — 逐版本变更

---

## 下一步（v0.8）

1. **能存字符串的容器**（结构体或字符串元素数组）→ 解锁自举 stage-2
2. 原生 `read_file` / `write_file`（FFI 到 CRT）
3. 包管理雏形（`bz.toml`）
4. 用 Breeze 写一个 200 行真实工具（发布验收）
