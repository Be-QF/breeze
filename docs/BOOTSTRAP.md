# Breeze 自举路径与本次成果（stage-1 已跑通）

> "自举"通常被当成一句口号。这里把它拆成三个可验证的级别，并给出每一级的**判定标准**——能跑通才算。

---

## 0. 三级定义

| 级别 | 定义 | 判定标准 |
|---|---|---|
| **stage-0** | 宿主语言（C++）实现语言的前端与执行器 | `breeze eval x.bz` 能跑 |
| **stage-1** | **用 Breeze 写的程序，处理 Breeze 源码** | 输出与 stage-0 语义一致 |
| **stage-2** | **用 Breeze 写的编译器，编译它自己的源码** | 自举产物与原实现输出逐字节等价 |

本次完成 **stage-1**，stage-2 的目标版本是 v0.9。

---

## 1. stage-1 做了什么（可复现）

```
$ breeze eval examples\lang\bootstrap\mini_eval.bz
mini_eval (stage-1, written in Breeze)
7
15
14
9
7
```

`mini_eval.bz` 全文用 Breeze 写成（约 200 行），它自己完成：

1. **读源码**：`read_file("...")` 拿到整个文件字符串；
2. **词法**：`len` / `s[i]` 逐字节扫描，跳过空白与 `//` 注释；
3. **语法**：递归下降 `expr → term → factor`，支持括号、一元负号、`+ - * /` 与优先级；
4. **求值**：边解析边求值，`print(...)` 输出结果。

输入文件 `input_expr.bz`：

```breeze
print(1 + 2 * 3);        → 7
print((4 - 1) * 5);      → 15
print(100 / 7);          → 14
print(2 * (3 + 4) - 5);  → 9
print(-3 + 10);          → 7
```

**这一级的含义**：Breeze 已经强到"能写一个编译器"——有字符串、有递归、有全局状态、有控制流、有函数。这是自举的门槛，越过去了。

验证入口：`tests\test_bootstrap.ps1`（golden 对比，退出码 0 = 通过）。

---

## 2. 为了 stage-1，语言补了什么（都是产品必需项）

| 能力 | 语法 | 实现位置 | 为什么必需 |
|---|---|---|---|
| 字符串长度 | `len(s)` | `interp.cpp::try_builtin` | 扫描源码必须知道边界 |
| 字符串取字节 | `s[i]` → 整数码 | `ast.h::Index` + `interp` | 词法分析的本质就是逐字符判断 |
| 整数转字符 | `chr(n)` | builtin | 输出/调试字符 |
| 读文件 | `read_file(p)` | builtin | 编译器必须能读源码 |
| 全局变量 | 顶层 `let` | `parser.cpp::run` + `Program::globals` | 词法器的读指针天然是全局状态 |

顺带修的坑：`while` 里不能 `break` —— stage-1 里用标志位绕过（`let done = 0; while (done == 0) {...}`）。这暴露了语言缺 `break`/`continue`，已记入 v0.7 待办。

---

## 3. stage-2 还差什么（诚实清单）

要让"Breeze 编译器编译 Breeze 编译器"，还缺这些**语言设施**：

| 缺口 | 影响 | 计划 |
|---|---|---|
| 数组 / 缓冲区 | 词法器要存 token 表，parser 要存节点池 | v0.6（`let a = [..]`、`a[i] =`） |
| 结构体 / 记录 | AST 节点必须是复合类型 | v0.7（`struct` + 字段访问） |
| 字符串可变拼接 | 生成代码文本需要 `s = s + t`（已有）+ 大量拼接的性能 | 已有语法，需 v0.6 的堆与引用计数 |
| 写文件 | 编译器要输出目标文件 | ✅ 解释器已提供 `write_file` |
| 到机器码的直出后端 | stage-2 的自举产物必须是可执行编译器，而不是解释器 | ✅ 已完成（x64 codegen + PE 写出器） |
| 模块/多文件 | 编译器自身的源码会超过单文件规模 | v0.7 |

**结论**：stage-1 证明"语言够用"；后端（x64 + PE）与写文件已经就位。stage-2 现在卡在**数据结构**：需要一个能存字符串的容器（结构体或字符串元素数组），否则编译器无法建符号表。这是 v0.8 的第一优先级。

---

## 4. 自举的工程价值（为什么值得现在做）

1. **它是最狠的语言测试**：能写编译器的语言，说明字符串、递归、作用域、控制流、错误处理全都站得住。任何语义漏洞都会在这里暴露——本次就是靠它发现"`while` 里的 `return` 会泄漏作用域"和"没有 `break`"。
2. **它锁定了语义**：stage-1 的输出进 golden 测试，后续任何后端（Flame / x64 / C++ 转译）与它不一致，CI 立刻红。
3. **它是产品叙事的地基**：对外说"自举语言"，必须拿得出 stage-1 的实际输出。现在拿得出。

---

## 5. 复现步骤

```powershell
# 1) 构建
.\build.ps1

# 2) 跑自举程序（stage-1）
.\breeze\breeze.exe eval .\examples\lang\bootstrap\mini_eval.bz

# 3) 验证 golden
.\tests\test_bootstrap.ps1

# 4) 换成你自己的输入
#    编辑 examples\lang\bootstrap\input_expr.bz，再跑第 2 步
```

输入语言范围（stage-1 支持）：

```
program := stmt*
stmt    := 'print' '(' expr ')' ';'
expr    := term (('+' | '-') term)*
term    := factor (('*' | '/') factor)*
factor  := NUMBER | '(' expr ')' | '-' factor
```

超出范围的输入会打印 `error: expected print` 并以退出码 1 结束——**错误是显式的，不静默跳过**。
