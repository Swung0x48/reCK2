# reCK2

对 Virtools `CK2.dll`（行为引擎）的重新实现，目标是 Ballance：保留全部 CK API（源码级），把脚本的行为图编译了再执行，行为和原版逐位一致。

A reimplementation of the Virtools CK2 behaviour engine for Ballance. It aims to keep every CK API at source level, to compile behaviour graphs instead of walking them, and to stay bit-exact with the original game.

## 它是什么

Ballance 的玩法逻辑写成 Virtools 的行为图：一个个积木块，用链接和参数连起来。原版的 `CK2.dll` 每一帧沿着图走一遍，决定哪些块该跑。reCK2 换掉的是这一层：

```mermaid
flowchart LR
  G["行为图"] --> B["图字节码<br/>程序，可以随时编辑"]
  A["CK API<br/>mod 和积木块"] --> B
  A --> S["状态库<br/>脚本和世界的状态"]
  B --> V["VM"]
  V <--> S
```

- **图字节码**：行为图的内部表示。用 CK API 改图，就是改字节码。
- **状态库**：脚本执行会变的状态集中存放，和程序分开，可以整份拷贝、比较、恢复。
- **VM**：设计成分档执行，各档的结果必须完全相同：
  - 忠实解释：按 CK 的调度规则一步步走，是其它档的对照标准；
  - 精简码：把图按进入时的状态编译成直路，省掉调度；
  - JIT：把精简码变成机器码。
- **CK API**：积木块和 mod 的源码照旧用 CK 的类和函数，重新编译即可；和 2002 年的 `CK2.dll` 不是二进制兼容。

验证的办法是对照：在能跑的引擎里把每次脚本执行录成轨迹，再在 reCK2 上重放，逐项比较。

## 用在哪里

- **回放 TAS 记录**：作为 TAS 播放器或 TAS Studio 的后端，快速、逐位一致地跑完一份记录，并支持时间线上的来回跳转和改后重算。
- **联机碰撞**：在 BallanceMMO 的服务端和客户端里执行玩法逻辑，和物理一起推进、回滚、重算。

## 构建和测试

需要 CMake 3.25 以上和一个 C++20 编译器（MSVC、GCC、Clang）。libx87 是子模块：克隆时加 `--recursive`，已有的检出里跑一次 `git submodule update --init`。

```
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

用多配置的生成器（Visual Studio）时，构建加 `--config <配置>`，测试加 `-C <配置>`。

构建选项 `RECK2_SORT`：CK 用不稳定排序的地方用哪个排序，`original`（默认，和原版一样）或 `stable`。只有 `original` 的构建能和 Ballanced 对照（`reck2-oracle-replay` 在别的取值下拒绝运行）。

构建选项 `RECK2_CK`（默认关）：CK API 那一层（`src/ck/`）和用源码编进来的积木块（[`docs/impl/n1-handles.md`](docs/impl/n1-handles.md)）。它要五份外部输入：Ballanced 的 CK2（头文件）、VxMath、积木块源码、标准运算库、Ballanced 的输入管理器，各用 `RECK2_CK2_DIR`、`RECK2_VXMATH_DIR`、`RECK2_BUILDINGBLOCKS_DIR`、`RECK2_PARAMOPS_DIR`、`RECK2_INPUTMANAGER_DIR` 给一个本地检出的根目录；没给的在配置时从 GitHub 拉取，提交都写在 [`sdk/inputs.txt`](sdk/inputs.txt)（默认构建也拉 VxMath，没有网络时要给 `RECK2_VXMATH_DIR`）。和真实数据的对照只在 MSVC 64 位的 RelWithDebInfo 构建上做。

## 文档

- [`docs/design.md`](docs/design.md)：设计。先看这一份。
- [`docs/spec/`](docs/spec)：规格，包括图字节码、精简码、轨迹格式、CK 接口逐个方法的归类、x87 和 SSE 运算、原版 VxMath 的函数。
- [`docs/impl/`](docs/impl)：分步的实现计划和[代码约定](docs/impl/conventions.md)。
- [`docs/notes/`](docs/notes)：调研记录，包括 [CK 的调度规则](docs/notes/ck-scheduling.md)。
- [`docs/measurements/`](docs/measurements)：普查和耗时的实测。
- [`HANDOFF.md`](HANDOFF.md)：给接手的人的交接说明和已定的决定。

## 目录

```
include/reck2/    公开头文件
src/              库的源码
tests/            测试，由 CTest 运行
tools/            命令行工具
  reck2-dump/       看图字节码
  oracle/           Ballanced 里的轨迹导出器
  oracle-replay/    在 reCK2 上重放轨迹并比较
  proto-check/      拿编进来的积木块的声明和轨迹里的实例比
third_party/      doyaGu 的 libx87，Bochs 的 x87 超越函数
docs/             文档
experiments/      在 Ballanced / BallanceMMO 上做的原型和测量脚本，不是产品代码
```

`experiments/scripts` 里的脚本带着写死的本机路径，换机器要改了才能跑。运行输出、二进制和公测录像不在仓库里。

## 致谢

reCK2 建立在 [doyaGu](https://github.com/doyaGu) 对 Virtools 和 Ballance 的重建工作上，没有这些项目就没有它。用到的有：

- [Ballanced](https://github.com/doyaGu/Ballanced)（MIT）：能跑起来的 Ballance，轨迹都从它的引擎里录。
- [CK2](https://github.com/doyaGu/CK2)（Apache-2.0）：行为引擎的源码级重建。CK 的规则以它为准；世界的类用它的头文件，脚本一侧十一个类的声明（`sdk/ck`）照它的公开部分写成，这些类的存取、拷贝和删除（`src/classes`）照它的源码改写。
- [CKBuildingBlocks](https://github.com/doyaGu/CKBuildingBlocks)（Apache-2.0）：积木块。源码直接编进来跑。
- [VxMath](https://github.com/doyaGu/VxMath)（Apache-2.0）：数学库，直接编进来用。默认构建也要它，只用头文件：排序调的是它的 `XSort`。
- [libx87](https://github.com/doyaGu/libx87)（MIT）：x87 的加减乘除、开方、取整和存取，子模块 `third_party/libx87`，直接编进来。
- [CKParameterOperations](https://github.com/doyaGu/CKParameterOperations)（Apache-2.0）：标准参数运算，直接编进来用。
- [CKRenderEngine](https://github.com/doyaGu/CKRenderEngine)（Apache-2.0）：实体变换和包围盒的规则来自它。
- [SdlInputManager](https://github.com/doyaGu/SdlInputManager)（没有许可证文件，代码不编进来）：输入管理器，按键参数类型的登记以它为准。
- [Virtools-SDK-2.1](https://github.com/doyaGu/Virtools-SDK-2.1)（没有许可证文件，不进仓库）：头文件和导入库，在本机编译对照原版 `CK2.dll` 的程序。

除 `sdk/ck` 里的声明和各处的补丁外，以上都按固定提交，或是子模块，或在构建时拉取，或只用来对照，不拷进仓库；其中几个取自 [Swung0x48](https://github.com/Swung0x48) 的 fork。

也感谢 [Bochs](https://github.com/bochs-emu/Bochs) 和 John R. Hauser 的 Berkeley SoftFloat：x87 超越函数来自它们。

## 相关项目和许可

- [BallanceMMO](https://github.com/Swung0x48/BallanceMMO)（BSD-3-Clause）。
- [BallanceModLoaderPlus](https://github.com/doyaGu/BallanceModLoaderPlus)：mod 加载器，新的 CK / BML SDK 要对接它。
- [libnmo](https://github.com/doyaGu/libnmo)（MIT）：`.nmo` 文件读写，计划用作文件前端。
- [ballance-tas](https://github.com/bzy-nya/ballance-tas)：2026-12-24 起按 GPL-3.0 许可（此前没有许可证文件）。本仓库是 BSD 3-Clause，所以只记录从它的文档、结构和源码读到的事实与做法，没有复制或改写它的代码。

本仓库自己的内容按 BSD 3-Clause 许可，见 [`LICENSE`](LICENSE)。例外：

- `experiments/patches` 里的补丁含有 Ballanced 及其 CK2、BuildingBlocks 等项目的源码片段，仍按它们各自的许可。
- `sdk/ck` 里的头文件照 [CK2](https://github.com/doyaGu/CK2) 的公开声明写成、私有部分换成了 reCK2 自己的，按 Apache-2.0 许可；每个文件开头写明出处和改动，许可全文见那里的 [`LICENSE`](sdk/ck/LICENSE)。
- `sdk/patches` 和 `hosts/ck2` 里的补丁含有 CK2、CKBuildingBlocks 和 CKRenderEngine 的源码片段（Apache-2.0），其中一些和 `hosts/tas-studio`、`hosts/own` 里的还含有 BallanceMMO 和 BallanceTASStudio 的，仍按它们各自的许可。
- `third_party/libx87` 是子模块，指向 doyaGu 的 [libx87](https://github.com/doyaGu/libx87)（`c` 分支），按 MIT 许可，见那里的 `LICENSE`。
- 核心库（`src/program/sort.cpp`）编进了 [VxMath](https://github.com/doyaGu/VxMath) 的排序，来自构建时拉取的头文件 `XSort.h`，按 Apache-2.0 许可；仓库里没有它的源码。
- `third_party/bochs-fpu/bochs/` 是 [Bochs](https://github.com/bochs-emu/Bochs) 的 x87 超越函数文件，逐字节不改，每个文件按它自己的条款：SoftFloat Release 2b 条款、Berkeley SoftFloat 3e 的 BSD-3、LGPL 2 或更新版本；编出的共享库 `reck2_bochs_fpu` 整体按 LGPL 2.1 或更新版本。见那里的 [`README.md`](third_party/bochs-fpu/README.md) 和 `UPSTREAM`。
