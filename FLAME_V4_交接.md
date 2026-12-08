# Flame v4 交接文档（控制流 + 内存 + 多指令版）

> 接续 chat.deepseek.com/share/elvll14uh02mpxx8vq 的 Breeze 项目线。
> 上一站停在「Flame 只认 MOVI/ADD/SUB/CMP/INC/JMP/JZ/HALT/NOP/PRINT，遇到别的就报错」。
> 这一站把 Flame 从"能算"推到"能跑真正的程序"。

---

## 1. 这一版新增了什么

| 类别 | 指令 | x86 编码 | VM 语义对齐点 |
|---|---|---|---|
| 调用 | `CALL 0x13` | `E8 rel32` | 硬件栈压 8 字节返回地址（VM 压 pc 下一条，深度等价） |
| 返回 | `RET 0x01` | `C3` | 弹回 CALL 压入的地址 |
| 条件跳转 | `JZ/JNZ/JLT/JGT/JLE/JGE` | `0F 84/85/82/87/86/83 rel32` | zf/!zf/cf/!cf&&!zf/cf\|\|zf/!cf —— VM 的 cf 就是无符号借位，与 x86 CF 同义 |
| 内存 | `LOAD 0x22` / `LOADW 0x23` | `mov r11,bmem` + `movzx r32,[r11+rs]` + `test` | `mem[rs]` 读 1/2 字节并置 zf=(值==0) |
| 内存 | `STORE 0x24` / `STOREW 0x25` | `mov r11,bmem` + `add r11,rs` + `mov [r11],r8/r16` | `mem[rs] = rd & 0xFF` / 16 位写 |
| 乘法 | `MUL 0x32` | `66 [REX] 0F AF modrm` | 16 位截断乘法 |
| 位运算 | `AND/OR/XOR 0x40/41/42` | `66 [REX] 21/09/31 modrm` | 与 VM 同 |
| 移位 | `SHL/SHR 0x43/0x44` | 计数进 `CL`，值经 `R10W` 中转 | `rd <<= (rs & 0x0F)`，16 位截断 |
| 入栈 | `PUSH/POP 0x28/0x29` | `66 [41] 50+r / 58+r` | 16 位栈槽（与 VM 的 sp-=2 一致） |
| 字符输出 | `PRINTCH 0x51` | 手搓 `WriteFile` 单字节 | >127 输出 `'?'`（同 charset 行为） |

`PRINT` 也一并改成 **CRLF 行尾**（原来是纯 LF），这样重定向到文件时与 `run` 模式逐字节相同。

---

## 2. 三个关键设计（改动都在这三处）

### 2.1 R12 栈锚点：任何 HALT 都干净退出

```
入口桩：push rbx; push rsi; push rdi; push r13; push r12; mov r12, rsp
HALT  ：mov rsp, r12; pop r12; pop r13; pop rdi; pop rsi; pop rbx; ret
```

程序如果在被调函数里直接 `HALT`（没 `RET`），硬件栈上还压着返回地址。
`mov rsp, r12` 一把把栈复位到顶层帧，避免把返回地址当宿主寄存器弹出去 → 崩溃。

### 2.2 PRINT/PRINTCH 动态对齐：任意调用深度都满足 Win64 ABI

顶层 `rsp ≡ 0 (mod 16)`，但每 `CALL` 一次就翻转到 `≡ 8`，静态写死 `sub rsp, 80` 会在第二层调用时破坏 16 字节对齐（`WriteFile` 内部可能用 `movaps`，对不齐就炸）。

做法：每条 PRINT/PRINTCH 自己 `mov r13, rsp; and rsp, -16; sub rsp, N`，结束 `mov rsp, r13`。
R13 非易失、Breeze 不用，安全。

### 2.3 固定槽位 + NOP 补齐：地址映射不可能错位

变长指令（PRINT=160B、PRINTCH=128B、LOAD=18B、STORE=16B、STOREW=17B、SHL=20B）统一：
先按最大长度算 `jit_len`，发射完 `while (pos < base + SLOT) emit(0x90)`。

**这条是硬规矩**：`jit_len` 与实际发射字节数必须一致，否则 `addr_map` 全体错位，
表现是「跳转目标落进指令中间」——本次 4 个 bug 里有 3 个是这么来的。

---

## 3. 本次踩过的坑（留给下次少走弯路）

| # | 现象 | 根因 | 修法 |
|---|---|---|---|
| 1 | PRINT 出 15 而不是 10；nested 只打一行就崩 | `mov r12,rsp` 与 `mov rsp,r12` 的 REX 位写反（`49 89 E4` / `4C 89 E4`） | 用 objdump 反汇编 dump 核对每条 |
| 2 | 所有条件跳转一执行就崩 | 条件码表写错位（`CC[op-0x10]` 差一格，`JZ` 拿到 0x00 = 非法指令） | 表按下标对齐写，别偷懒 |
| 3 | 递归阶乘算错、跳转落到指令中间 | `PUSH/POP` 的 `jit_len` 写 3，实际发射 2 字节 | 槽位补齐 + 两遍扫描共用同一函数 |
| 4 | `memory_map.bz` 崩 | `STORE` 的 `jit_len` 写 15，实际 16 字节 | 同上 |
| 5 | `SHR` 完全不生效 | `mov rd16, r10w` 的 REX 用了 B 位（应为 R 位）：`66 41 89 D0` 被译成 `mov r8w, dx` | `66 44 89 D0` = `mov ax, r10w` |

调试手段：`set FLAME_DUMP=1` 会把生成的机器码落盘成 `<程序>.jit.bin`，然后

```
objdump -D -b binary -m i386:x86-64 -M intel xxx.bz.jit.bin
```

**这是 Flame 唯一的可信真相**，比读代码猜快十倍。

---

## 4. 现在的覆盖率

```
examples/ 共 35 个 .bz 用例：PASS 28，SKIP 7（缺指令），FAIL 0
```

跑法：

```
powershell -ExecutionPolicy Bypass -File .\tools\test_flame.ps1
```

它会逐个用例跑 `run` 与 `flame`，把"程序可见输出"归一化后逐字节比对，退出码 0 = 全绿。

仍然 SKIP 的 7 个：

| 缺口 | 涉及用例 |
|---|---|
| `READCH 0x52`（读 stdin） | cat / echo / is_digit / tokenize |
| `SYSCALL 0x60`（文件读写） | file_io / mini_compiler |
| 旧伪指令 `LOADR`（解释器也不认） | strprint |

---

## 5. 已知语义分叉（不是 bug，是取舍，写下来免得下次当成 bug 查）

1. **栈是两套**：`PUSH/POP` 与 `CALL` 都走硬件栈；VM 的 `PUSH` 走 64KB 内存软栈（`sp`）。
   只要 PUSH/POP 成对、不与 CALL 交叉，行为一致；但如果程序 `PUSH` 之后用 `LOADW` 去读栈上的值，两边就不一样了。
2. **`LOAD` 会清 CF**：VM 的 `LOAD` 只设 `zf`、不动 `cf`，而 x86 的 `test` 会把 CF 清零。
   只有在"LOAD 之后不看 CMP 直接 JLT/JGT"这种写法上才会暴露。
3. **`PRINT` 保存了 flags**（`pushfq/popfq`），但有代价：每条 PRINT 多 2 字节。

---

## 6. 下一步（按性价比排序）

1. **`READCH 0x52`**：`GetStdHandle(STD_INPUT_HANDLE)` + `ReadFile` 读 1 字节，失败回 0 并置 zf。照 PRINTCH 的模子抄，槽位 128 够。→ 一次解锁 4 个用例。
2. **`SYSCALL 0x60`**：宿主侧注册 `fopen/fread/fwrite` 三个函数指针，机器码里遍历 C 字符串（先解决"字符串长度未知"的循环）→ 解锁 file_io / mini_compiler，也是 mini 编译器能落盘 exe 的前提。
3. **`DIV 0x33`**：`DX:AX / rs`，注意 `rd` 可能就是 AX/DX，得先备份；`rs==0` 时 VM 是"不除、保持原值"，x86 会 `#DE` 崩，必须插 `cmp rs,0 / je skip`。
4. **真正的自举**：等 READCH+SYSCALL 齐了，`mini_parser.bz`（已经能在 Flame 上跑）就能吃自己的 `.bz` 源文件 → 用 Breeze 生成 Breeze 机器码，Run 模式当"引导编译器"。
   这一步做完，Breeze 才算真的落地：**汇编器本身用 Breeze 写**。

---

## 7. 构建与运行

```powershell
# 编译（RedPanda 自带 mingw，注意 PATH 里有 g++ 才能跑生成的 exe）
& "C:\Program Files\RedPanda-Cpp\mingw64\bin\g++.exe" -std=c++17 -O2 -static `
    main.cpp assembler.cpp vm.cpp -o breeze.exe

# 运行
.\breeze\breeze.exe run  .\examples\hello2.bz    # 解释器（唯一真相）
.\breeze\breeze.exe flame .\examples\hello2.bz   # JIT（同输出）
.\breeze\breeze.exe dis  .\hello.bin             # 反汇编
.\breeze\breeze.exe compile .\examples\fact.bz   # 转译 C++ 再 g++ 编译

# 调机器码
$env:FLAME_DUMP=1; .\breeze\breeze.exe flame .\examples\flame_print.bz; Remove-Item Env:\FLAME_DUMP
objdump -D -b binary -m i386:x86-64 -M intel .\examples\flame_print.bz.jit.bin
```

文件状态：

- `breeze\main.cpp` —— Flame v4（本次改动全在这一个文件）
- `breeze\breeze.exe` —— v4 构建（旧版留档 `breeze_v3_20261120.exe`）
- `tools\test_flame.ps1` —— 回归脚本（28 PASS / 0 FAIL）
- `examples\flame_*.bz` —— Flame 专项用例（控制流、递归、边界、回绕、寄存器映射）
- `examples\test_*.bz` —— 单指令最小用例（store/load、printch、移位）
