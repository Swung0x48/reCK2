# reCK2

对 Virtools `CK2.dll` 的重新实现，目标是 Ballance：保留全部 CK API（源码级），内部换成“图字节码 + 状态库 + VM + JIT”，行为和原版逐位一致。

A reimplementation of the Virtools CK2 runtime for Ballance: every CK API kept at source level, with behaviour graphs held as an editable bytecode, a new state store underneath, and a tiered VM (faithful interpreter, lean interpreter, JIT) that must stay bit-exact with the original game.

**现在的状态：刚开始实现。** 第一轮做核心库，分步计划在 [`docs/impl/n1-core.md`](docs/impl/n1-core.md)；目前有构建和测试的骨架，图字节码的程序部分和编辑操作（S2、S3），以及它的编码（S4：二进制、文本转储、哈希，命令行工具 `reck2-dump`）。仓库里另有设计文档、规格草稿、调研笔记、实测结果，以及在 Ballanced 上做的原型和测量脚本。

## 构建和测试

需要 CMake 3.25 以上和一个 C++20 编译器（MSVC、GCC、Clang）。

```
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

用多配置的生成器（Visual Studio）时，构建加 `--config <配置>`，测试加 `-C <配置>`。

构建选项 `RECK2_SORT`：CK 用不稳定排序的地方用哪个排序，`original`（默认，和原版一样）或 `stable`。只有 `original` 的构建能和 Ballanced 对照（`reck2-oracle-replay` 在别的取值下拒绝运行）。

构建选项 `RECK2_CK`（默认关）：CK 的把手层 `src/ck/` 和这一轮编进来的积木块（[`docs/impl/n1-handles.md`](docs/impl/n1-handles.md)）。它要五份外部输入：Ballanced 的 CK2（头文件）、VxMath、积木块源码、标准运算库、Ballanced 的输入管理器，各用 `RECK2_CK2_DIR`、`RECK2_VXMATH_DIR`、`RECK2_BUILDINGBLOCKS_DIR`、`RECK2_PARAMOPS_DIR`、`RECK2_INPUTMANAGER_DIR` 给一个本地检出的根目录；没给的在配置时按固定提交从 GitHub 拉取（`src/ck/CMakeLists.txt`）。和真实数据的对照只在 MSVC 64 位的 RelWithDebInfo 构建上做。

## 从哪看起

- [`HANDOFF.md`](HANDOFF.md)：做到哪了、已定的决定、还开着的问题、下一步。
- [`docs/design.md`](docs/design.md)：设计文档（只保留最新的一版；早先的草稿在仓库历史里）。
- [`docs/measurements/n0/README.md`](docs/measurements/n0/README.md)：第一步普查的结果。

## 目录

```
include/reck2/                    公开头文件
src/                              库的源码
tests/                            测试，每个文件是一个由 CTest 运行的程序
tools/                            命令行工具：reck2-dump；proto-check/ 拿编进来的积木块的声明和轨迹里的实例比；oracle/ 是 Ballanced 里的对照导出器，oracle-replay/ 在 reCK2 上重放它的轨迹（带把手层构建时，编进来的积木块用它们自己的函数真跑）
.github/workflows/                CI：Windows MSVC、Linux GCC 和 Clang
docs/
  design.md                       设计文档
  spec/                           规格草稿：图字节码、CK 接口逐个方法的归类
  impl/                           实现的分步计划和代码约定
  notes/                          调研和原型记录
    ck-scheduling.md                CK 的调度规则（Ballanced CK2 源码，带文件:行）
    script-walks-inventory.md       BallanceMMO 现有的脚本遍历和补丁清单
    ck-static-plan.md               加载时静态执行计划（S1）的记录
    native-energy-prototype.md      Gameplay_Energy 原生原型（第 1、2 档）
    compact-energy-poc.md           Gameplay_Energy 手写紧凑帧：结果和拆解
    server-particle-light.md        服务端粒子轻量更新的记录
  measurements/                   实测
    RESULTS.md / COMPARE.md / PROFILE.md / summary2.txt   和 ballance-tas、原版的耗时对比
    prototype-census/               L1–L13 用到的积木块原型普查（静态）
    n0/                             运行时普查：每次执行改多少、时间花在哪、原型、改图
experiments/                      在 Ballanced / BallanceMMO 实验树上做的东西，不是产品代码
  patches/                          原型和诊断的补丁（对 Ballanced CK2、BuildingBlocks、BallanceMMO）
  poc/                              手写紧凑帧的源码和核对结果
  scripts/                          打补丁、构建、跑测量、汇总用的脚本
```

`experiments/scripts` 里的脚本带着写死的本机路径（`D:\repos\...`、`C:\Users\USERNAME\...`），是做过什么的记录，换机器要改路径才能跑。运行输出、二进制、公测 journal 不在仓库里。

## 相关项目和许可

- [Ballanced](https://github.com/doyaGu/Ballanced)（MIT）及其 CK2、BuildingBlocks（Apache-2.0）：现有的 CK2 源码级重建。`experiments/patches` 里对它们的补丁含有它们的源码片段，按各自的许可使用。
- [BallanceMMO](https://github.com/Swung0x48/BallanceMMO)（BSD-3-Clause）。
- [BallanceModLoaderPlus](https://github.com/doyaGu/BallanceModLoaderPlus)：mod 加载器，新的 CK / BML SDK 要对接它。
- [libnmo](https://github.com/doyaGu/libnmo)（MIT）：`.nmo` 文件读写，计划用作文件前端。
- [SdlInputManager](https://github.com/doyaGu/SdlInputManager)：Ballanced 的输入管理器，`RECK2_CK` 构建的外部输入（按固定提交拉取）。没有许可证文件。它的代码一行都不编进来、不拷进仓库；Key Event 读的 Keyboard Key 参数类型由它登记，以后只照这个事实写一行登记。
- [ballance-tas](https://github.com/bzy-nya/ballance-tas)：没有许可证文件。这里只记录从它的文档和结构读到的事实，没有使用它的代码。

本仓库自己的内容按 BSD 3-Clause 许可，见 [`LICENSE`](LICENSE)。例外：

- `experiments/patches` 里来自其它项目的源码片段仍按它们各自的许可。
- `third_party/bochs-fpu/bochs/` 是 [Bochs](https://github.com/bochs-emu/Bochs) 的 x87 超越函数文件，逐字节不改，每个文件按它自己的条款：SoftFloat Release 2b 条款、Berkeley SoftFloat 3e 的 BSD-3、LGPL 2 或更新版本；编出的共享库 `reck2_bochs_fpu` 整体按 LGPL 2.1 或更新版本。见那里的 [`README.md`](third_party/bochs-fpu/README.md) 和 `UPSTREAM`。
