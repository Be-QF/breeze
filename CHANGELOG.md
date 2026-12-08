# Changelog

All notable changes to Breeze are documented here.
Format follows [Keep a Changelog](https://keepachangelog.com/), versions follow SemVer.

## [0.7.12] — 2026-12-08

`to_int` compiles natively: the standard library is now level on both backends.

### Added

- `to_int(s)` in the native backend: optional leading sign, digit loop, stops at the
  first non-digit (the interpreter raises instead; documented difference)
- `examples/lang/strnum2.bz` golden, including `to_int -> str` round-trips

### Status

Every builtin listed in `docs/STDLIB.md` now runs on both backends except file I/O
(`read_file` / `write_file`, interpreter only) and `push` beyond capacity 8.

### Tests

lang 23, jit 17, build 17, flame 28, bootstrap PASS

## [0.7.11] — 2026-12-08

`ord` / `chr` compile natively.

### Added

- `ord(s)` reads the first byte, exiting with code 2 on an empty string (same as eval)
- `chr(n)` allocates one byte on the heap and returns (ptr, 1)
- `examples/lang/strchr.bz` golden, including `chr(ord("Q"))`

### Tests

lang 22, jit 16, build 16, flame 28, bootstrap PASS

## [0.7.10] — 2026-12-08

`find` compiles natively; the string library is complete on both backends.

### Added

- `find(s, sub)` in the native backend: nested scan returning the first index or -1,
  covering empty needles and needles longer than the haystack
- `examples/lang/strfind.bz` golden

### Fixed

- `lea rax,[r8+rcx]` was emitted with REX.R set, which silently produced
  `lea r8,[r8+rcx]` and overwrote the haystack pointer (segfault)

### Tests

lang 21, jit 15, build 15, flame 28, bootstrap PASS

## [0.7.9] — 2026-12-08

`substr` compiles natively.

### Added

- `substr(s, start, count)` in the native backend: both ends are clamped with
  `cmp`/`cmov`, the result is a pointer into the original string plus a length
- `examples/lang/strsub.bz` golden, covering normal, over-long, out-of-range and
  negative starts

### Tests

lang 20, jit 14, build 14, flame 28, bootstrap PASS

## [0.7.8] — 2026-12-08

`upper` / `lower` compile natively.

### Added

- byte-wise case conversion in the native backend: the source string is copied into
  the heap and ASCII letters are shifted in place
- `examples/lang/strcase.bz` golden, including `"say " + upper(word)`

### Fixed

- `jmp rel32` back-edge offset was computed with the rel8 formula (pos+2 instead of
  pos+5), so the copy loop jumped three bytes short and produced garbage

### Tests

lang 19, jit 13, build 13, flame 28, bootstrap PASS

## [0.7.7] — 2026-12-08

`str(n)` compiles natively, so strings can carry numbers.

### Added

- `str(n)` in the native backend: hand-rolled itoa into the heap, returns (ptr, len),
  handles negatives, and participates in `+` concatenation
- `examples/lang/strnum.bz` golden: `"n = " + str(123)` → `n = 123`

### Fixed

- `str(...)` now counts as a string expression, so `print(str(n))` and
  `"a" + str(n)` take the string path instead of printing a raw pointer

### Tests

lang 18, jit 12, build 12, flame 28, bootstrap PASS

## [0.7.6] — 2026-12-08

REPL speaks the source language.

### Added

- `breeze` with no arguments starts a source-language REPL: bare statements such as
  `print(1 + 2);` are wrapped in `fn main() { ... }` and executed immediately;
  complete `fn` programs are accepted as-is
- `:asm` switches to the bytecode dialect, `:lang` switches back; assembly is also
  tried automatically if the source parse fails
- prompt/output tuned for interactive use (`...` continuation, `bye` on exit)

### Tests

lang 17, jit 11, build 11, flame 28, bootstrap PASS (REPL is exercised manually)

## [0.7.5] — 2026-12-08

`abs` reaches the native backend; release process documented.

### Added

- `abs(n)` compiles to `mov/neg/cmp/cmovl` (branch-free)
- `docs/RELEASE.md`: pre-release checklist (build, five suites, semantic contract,
  docs, benchmarks, version/tag, known gaps)
- math.bz golden extended with `abs` cases

### Tests

lang 17, jit 11, build 11, flame 28, bootstrap PASS

## [0.7.4] — 2026-12-08

Standard library: number parsing, absolute value, file writing.

### Added

- `to_int(s)` parses a decimal string (raises on garbage)
- `abs(n)` integer absolute value
- `write_file(path, content)` writes bytes, returns the byte count
- `examples/lang/stdlib2.bz` as a golden

### Tests

lang 17, jit 11, build 11, flame 28, bootstrap PASS

## [0.7.3] — 2026-12-08

`breeze jit` now supports foreign calls too.

### Added

- the JIT resolves every `extern fn` through LoadLibraryA/GetProcAddress at start-up
  and parks the address in a data-area cell; generated code reads the cell and calls
- `ffi.bz` runs identically under `eval`, `jit` and a standalone exe (42 / 7 / 5)

### Tests

lang 16, jit 11, build 11, flame 28, bootstrap PASS

## [0.7.2] — 2026-12-08

Standard library: `min` / `max` / `clamp`, plus a written reference.

### Added

- `min(a, b)`, `max(a, b)`, `clamp(x, lo, hi)` in the interpreter and the native
  backend (the latter lowers them to `cmp` + `cmov`, no branches)
- `docs/STDLIB.md`: every builtin with its signature and per-backend support status
- `examples/lang/math.bz` as a golden

### Tests

lang 16, jit 10, build 11, flame 28, bootstrap PASS

## [0.7.1] — 2026-12-08

Native FFI: `extern fn` declarations now compile into standalone executables.

### Added

- dynamic PE import table: one descriptor per declared library, ILT/IAT/hint-name
  entries generated at compile time, three runtime imports (GetStdHandle, WriteFile,
  ExitProcess) always present
- native call path: arguments go to RCX/RDX/R8/R9, the callee address is loaded from
  its IAT cell, result comes back in RAX
- `examples/lang/ffi.bz` now compiles to `ffi.exe` and prints 42 / 7 / 5

### Fixed

- `.rdata` import offsets were treated as absolute RVAs and mapped past the image
  start (negative file offset, crash during `build`)

### Limitations

- integers only (no pointer/string arguments across the boundary yet)
- `breeze jit` still rejects foreign calls (needs a host-side symbol resolver)

## [0.7.0] — 2026-12-08

FFI begins: the interpreter can call C functions from any dynamic library.

### Added

- `extern fn name(a, b) from "lib.dll";` top-level declarations
- interpreter FFI dispatch: loads the library once (LoadLibraryA / dlopen), resolves
  the symbol, calls it with up to 4 integer arguments, returns an integer
- example: `examples/lang/ffi.bz` calls `labs` / `abs` from `msvcrt.dll`
- native backend reports foreign calls explicitly (`native FFI lands in v0.7`) instead
  of silently failing

### Limitations

- FFI arguments/returns are integers only (no strings/pointers yet)
- the native backend does not emit foreign calls yet — `breeze eval` only
- overload/ABI details beyond the 4-integer-register convention are not modelled

## [0.6.0] — 2026-12-08

Native backend milestone: Breeze compiles its own source to x86-64 machine code and
emits standalone Windows executables without any external assembler or linker.

### Added

- **Native x86-64 backend** (`breeze jit`): AST → machine code, executed via `VirtualAlloc`.
  - integers, arithmetic, comparisons, `&&`/`||`, unary operators
  - `let` / assignment, globals, `if`/`else`, `while`
  - **functions, parameters, recursion** (frame-based calling convention, `fib(30)` verified)
  - **`break` / `continue`** with a compile-time loop stack
  - **strings**: literals, string variables (ptr+len slots), `+` concatenation via a
    bump heap, and direct `WriteFile` output
- **Standalone PE32+ writer** (`breeze build`): hand-written DOS/COFF/optional headers,
  `.text` + `.rdata`, import descriptor, ILT/IAT, hint-name table for
  `kernel32!GetStdHandle` / `kernel32!WriteFile`. No linker involved.
- **String standard library builtins**: `upper`, `lower`, `substr`, `find`
  (plus the existing `len`, `ord`, `chr`, `str`, `read_file`, `push`).
- `tools/balance.ps1`: DeepSeek balance sentinel (reads key from env or `.secrets/`).

### Changed

- Codegen now emits a `CodeBlob` (code + data image) shared by the JIT and the PE writer,
  so both paths run byte-identical code.
- Native backend diagnostics are explicit about what is missing instead of failing vaguely:
  - string values: `print-only in the native backend; concatenation and string variables arrive in v0.7`
  - arrays: `arrays are not supported by the native backend yet (v0.7)`

### Native arrays (added)

- array literals `[1, 2, 3]`, index reads and writes (bounds-checked), `len(array)`,
  and `push(array, value)` are compiled to native code
- layout is `[len][cap][elem0][elem1]...` on a bump heap; capacity is 8 for small
  literals, so `push` never reallocates in this version
- out-of-range access and `push` past capacity call `ExitProcess(2)`, matching the
  interpreter's exit code
- arrays passed as function parameters work natively: `len(param)` reads the length
  word and `param[i]` indexes it (the backend treats an unknown local used with `len`
  as an array parameter)

### Known limitations (documented, not hidden)

- Native backend does **not** support closures or function values yet —
  `breeze eval` does, and the tests record the gap as SKIP.
- String values ARE supported natively: literals, string variables (two frame slots)
  and `+` concatenation through a bump heap in `.rdata` / the JIT data area.
- PE writer supports a single `.text` page (4 KiB) of code and 1 KiB of program data.
- No relocation table and no ASLR: the image is fixed at `0x140000000` by design.

### Tests

| Suite | Result |
|---|---|
| `tests/test_lang.ps1` | 15 PASS / 0 FAIL |
| `tests/test_jit.ps1` | 9 PASS / 6 SKIP / 0 FAIL |
| `tests/test_build.ps1` | 10 PASS / 5 SKIP / 0 FAIL |
| `tests/test_flame.ps1` | 28 PASS / 7 SKIP / 0 FAIL |
| `tests/test_bootstrap.ps1` | PASS (stage-1) |

Benchmarks (Windows x64, MinGW g++ 11.4 -O2 baseline):

| Workload | Breeze | gcc -O2 | Ratio |
|---|---|---|---|
| 10M integer loop (`jit`, incl. compile) | 145 ms | 137 ms | 1.06× |
| `fib(30)` (`jit`, incl. compile) | 145 ms | 122 ms | 1.19× |
| 10M loop (`build` exe) | 146 ms | 137 ms | 1.06× |

## [0.5.0] — 2026-12-08

Source language and self-hosting stage-1.

### Added

- Source language: `fn` / `let` / `if` / `else` / `while` / `return` / `print`,
  expressions with precedence, string concatenation, recursion.
- Closures, higher-order functions (functions as values), default arguments.
- Arrays: literals, index read/write, `len`, `push`.
- Global `let`, `break` / `continue`.
- Chinese keyword aliases + UTF-8 identifiers + full-width punctuation.
- `breeze eval` (reference interpreter, semantic ground truth) and `breeze ast`.
- **Bootstrap stage-1**: `examples/lang/bootstrap/mini_eval.bz`, a Breeze-written
  front-end that lexes, parses and evaluates a Breeze subset.

## [0.4.0] — 2026-11

Bytecode layer.

### Added

- Bytecode VM, assembler, disassembler, C++ transpiler (`compile`).
- **Flame**: hand-written x86-64 JIT for the bytecode dialect — control flow, memory
  access, arithmetic, character output, 16-bit wrapping semantics identical to the VM.
