# 发布检查清单（v0.7.x → v1.0）

> 每次打 tag、发版、对外宣布之前，逐条过一遍。**任何一条不通过就不发。**

---

## 1. 构建

```powershell
.\build.ps1 -Clean
.\breeze\breeze.exe --version
```

- [ ] 干净构建零错误
- [ ] `--version` 输出与 `include/breeze/version.h` 一致
- [ ] 构建产物在 `breeze\breeze.exe`（不依赖 MinGW 运行时以外的东西）

## 2. 测试（五套必须全绿）

```powershell
.\tests\test_lang.ps1
.\tests\test_jit.ps1
.\tests\test_build.ps1
.\tests\test_flame.ps1
.\tests\test_bootstrap.ps1
```

- [ ] 全部 `FAIL=0`
- [ ] `SKIP` 数量与 `CHANGELOG` 里记录的已知缺口一致（不允许"悄悄变多"）

## 3. 语义一致性（产品合同）

- [ ] `breeze eval` 与 `breeze jit` 对同一程序输出逐字节一致
- [ ] `breeze build` 产出的 exe 与 `eval` 输出逐字节一致
- [ ] `breeze run` 与 `breeze flame` 对字节码程序输出逐字节一致
- [ ] 诊断格式仍为 `file:line:col: error: ...`
- [ ] 退出码仍为 0/1/2/3，无新增语义

## 4. 文档

- [ ] `README.md` 的状态表没有"已支持但测试未覆盖"的条目
- [ ] `CHANGELOG.md` 有本次版本条目，含测试数字与基准
- [ ] `docs/STDLIB.md` 的每个内建都标了 eval/native 支持状态
- [ ] `docs/ARCHITECTURE.md`、`docs/COMPILER.md`、`docs/BOOTSTRAP.md` 无过时结论

## 5. 性能（与上一次发版对比）

```powershell
.\tools\bench.ps1
```

- [ ] 启动时间无回退（>20% 视为回退）
- [ ] 前端解析吞吐无回退
- [ ] `jit` / exe 的循环基准不超过 `gcc -O2` 的 1.3 倍
- [ ] 记录本次数字到 `CHANGELOG`

## 6. 版本与产物

- [ ] `version.h` 三处（MAJOR/MINOR/PATCH 与 STRING）同步
- [ ] `git log` 干净，提交信息可读
- [ ] 打 tag：`git tag -a v0.7.x -m "..."`（**由用户执行**，agent 不 push）
- [ ] 产物：`breeze.exe` + `examples/` + `README/CHANGELOG/LICENSE` 打包
- [ ] 发布说明引用 `CHANGELOG` 对应段落

## 7. 已知缺口（发版时必须如实写在发布说明）

当前（v0.7.4）仍缺：

- 原生后端不支持：`to_int`、`str`、`upper/lower/substr/find`、`read_file/write_file`、闭包、函数值、浮点
- 原生数组：元素只能是整数，`push` 上限 8
- FFI：仅整数参数/返回值，无指针与字符串
- 无包管理器、无模块系统、无 `try/catch`
- 自举仅到 stage-1（Breeze 写的前端能处理 Breeze 子集），stage-2 未开始

---

## 8. 发布后

- [ ] `git push`（用户执行）
- [ ] GitHub Release 附 `breeze.exe` 与 CHANGELOG 摘要
- [ ] 记录余额/CI 结果，确认 CI 在 `windows-latest` 上通过
