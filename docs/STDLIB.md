# Breeze 标准库参考（v0.7）

> 每个内建都注明两种后端是否支持：**eval**（参考解释器）/ **native**（`jit` 与 `build`）。
> `native` 一栏写 ✅ 的，意味着 `breeze jit` 和编译出的 exe 行为与 `eval` 逐字节一致。

---

## 字符串

| 函数 | 签名 | 说明 | eval | native |
|---|---|---|---|---|
| `len` | `len(s) -> i64` | 字节长度 | ✅ | ✅ |
| `ord` | `ord(s) -> i64` | 首字节码值，空串报错 | ✅ | ❌ |
| `chr` | `chr(n) -> str` | 整数转单字符 | ✅ | ❌ |
| `str` | `str(v) -> str` | 任意值转显示字符串 | ✅ | ✅（整数） |
| `upper` | `upper(s) -> str` | 大写 | ✅ | ✅ |
| `lower` | `lower(s) -> str` | 小写 | ✅ | ✅ |
| `substr` | `substr(s, start, len) -> str` | 子串，两端自动截断 | ✅ | ✅ |
| `find` | `find(s, sub) -> i64` | 首次出现位置，找不到返回 `-1` | ✅ | ✅ |
| `to_int` | `to_int(s) -> i64` | 十进制解析，非法输入报错 | ✅ | ❌ |
| `ord` | 见上 | 仅解释器 | ✅ | ❌ |
| 索引 | `s[i] -> i64` | 第 i 个字节的码值，越界报错 | ✅ | ✅ |
| 拼接 | `a + b` | 两侧任一为字符串即为拼接 | ✅ | ✅ |

字符串在原生后端：字面量与字符串变量（占 `{ptr, len}` 两个帧槽）、拼接通过数据区 bump 堆完成。

---

## 数学

| 函数 | 签名 | 说明 | eval | native |
|---|---|---|---|---|
| `min` | `min(a, b) -> i64` | 较小值 | ✅ | ✅ |
| `max` | `max(a, b) -> i64` | 较大值 | ✅ | ✅ |
| `clamp` | `clamp(x, lo, hi) -> i64` | 限制区间 | ✅ | ✅ |
| `abs` | `abs(n) -> i64` | 绝对值 | ✅ | ✅ |

原生后端把这三个编译成 `cmp` + `cmov`，没有分支跳转。

---

## 数组

| 函数/语法 | 签名 | 说明 | eval | native |
|---|---|---|---|---|
| 字面量 | `[a, b, c]` | 创建数组 | ✅ | ✅ |
| `len` | `len(a) -> i64` | 元素个数 | ✅ | ✅ |
| 索引读 | `a[i] -> i64` | 越界报错 | ✅ | ✅ |
| 索引写 | `a[i] = v` | 越界报错 | ✅ | ✅ |
| `push` | `push(a, v) -> i64` | 追加，返回新长度 | ✅ | ✅（容量 8 内） |

原生后端的数组布局：`[len][cap][elem0][elem1]...`，元素是 8 字节整数。
数组作为函数参数可用（`len(param)` / `param[i]`）。

**限制**：原生后端的数组元素只能是整数；字符串元素、嵌套数组、`push` 超出预分配容量都不支持。

---

## 文件

| 函数 | 签名 | 说明 | eval | native |
|---|---|---|---|---|
| `read_file` | `read_file(path) -> str` | 读取整个文件为字符串 | ✅ | ❌ |
| `write_file` | `write_file(path, s) -> i64` | 写文件，返回字节数 | ✅ | ❌ |

---

## 外部函数（FFI）

```breeze
extern fn labs(x) from "msvcrt.dll";

fn main() {
    print(labs(0 - 42));   // 42
}
```

| 项 | eval | native |
|---|---|---|
| 声明 `extern fn` | ✅ | ✅ |
| 调用（≤4 个整数参数，整数返回） | ✅ | ✅（jit 走宿主解析，exe 走 PE 导入表） |
| 字符串/指针参数 | ❌ | ❌ |

原生后端在编译期把每个声明写进 `.rdata` 的导入表，调用点从 IAT 槽读地址后 `call`。

---

## 内建一览（按用途）

```
字符串  len ord chr str upper lower substr find
数学    min max clamp
数组    len push
文件    read_file
FFI     extern fn ... from "lib"
```

---

## 尚未提供（明确记录）

- `to_float` / 浮点类型（当前只有 i64）
- 数组的 `pop` / `insert` / `slice`
- 动态容量增长（`push` 超过容量 8 会 `ExitProcess(2)`）
- 文件写入（`write_file`）、目录操作
- 时间、随机数、正则

这些都在 v0.8 标准库计划里。
