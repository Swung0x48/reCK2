# 宿主补丁

把 reCK2 装进现成的 CK2、以及用它的宿主，所需要的改动。计划见 [`docs/impl/script-goal.md`](../docs/impl/script-goal.md)。这里只有补丁和小工具；引擎的源码、游戏文件和参考 TAS 都不在仓库里。

> **这个目录是今天的播放器，也是以后的对照。** 新的做法里脚本一侧的类是 reCK2 自己的，不再是给 CK2 的类打补丁（[`HANDOFF.md`](../HANDOFF.md) 开头）。那样的播放器用的补丁和次序在 [`sdk/patches/order.txt`](../sdk/patches/order.txt)：一半就是这里的，另一半是这里的补丁去掉脚本类以后剩下的。[`sdk/engine.py`](../sdk/engine.py) 按它构建无画面引擎和播放器：它现在能玩，和这里的播放器结果相同；它的补丁和“宿主不要的就不做”的表在 [`own/`](own)，逐条的去处和它的门槛见 [`own-player-gate.md`](../docs/impl/own-player-gate.md)；没查到的部分写在 [`check.py`](../sdk/check/check.py) 开头。

| 目录 | 是什么 | 打在哪 |
|---|---|---|
| `ck2/` | 对 CK2（和少数积木块）的补丁，路径从 BallanceMMO 的根目录算起 | [`sdk/inputs.txt`](../sdk/inputs.txt) 里的提交（`tas-studio/0015`），连同 BallanceTASStudio 自己的补丁；其中 `0006`、`0009` 由这里的同名文件替掉 |
| `tas-studio/` | 对无头 TAS 播放器的补丁（`engine/host`） | BallanceTASStudio `0a5b6af`（v1.12.2 之后） |
| `image/` | 脚本状态的连续块里认识 CK 的那一半（源文件，和引擎一起编译） | 连同 `src/image/`、`include/reck2/image/` 的两个文件拷进 `engine/host/` |
| `lean/` | 精简码在 CK 对象上的那一半：读活的图、CK 对象的后端、听通知的驱动 | 不拷也不打：引擎按固定的提交编译整个仓库里的这一份（0108） |
| `unwatched/` | 没人看、没人听时换进去的空块、不执行的脚本（源文件，和引擎一起编译），以及它们允许改动的状态清单 | 拷进 `engine/host/` |
| `own/` | 新播放器的补丁；宿主的需要和省掉什么的表（`host_needs`），在图上改的几处（`script_edits`），程序的 `new` 和 `delete`（`allocator`），都和引擎一起编译；比较每个行为跑了几次的 `runs_diff.py`；`census/` 让今天的播放器也数次数、写对象的转储，只为当对照构建 | `0001`（播放器）和 `0002`（快照）由 `sdk/engine.py` 打；`census/` 由门槛的工具打 |
| `tools/` | 读量出来的结果，比较完整状态；`reference-set.txt` 说这棵树按哪一组参考比 | — |

`ck2/0101` 和 `tas-studio/0001`、`ck2/0103` 和 `tas-studio/0002`、`ck2/0105` 和 `tas-studio/0004`、`ck2/0107` 和 `tas-studio/0005`、`ck2/0109` 和 `tas-studio/0007`、`ck2/0110` 和 `tas-studio/0008`、`ck2/0111` 和 `tas-studio/0009`、`ck2/0112` 和 `tas-studio/0010`、`ck2/0114` 和 `tas-studio/0011`、`ck2/0115` 和 `tas-studio/0013` 各是一对，要一起用。`tas-studio/0003` 只给对照用：导出状态时写对象名，记下每个 tick 谁在跑。`ck2/0108`、`0118` 和 `tas-studio/0012` 是一组，它们还要 `ck2/0114` 和 `tas-studio/0011`。`ck2/0113` 是 `0114` 的地基，`ck2/0104`、`0106`、`0116` 各自独立。两边都按编号打，没有 `tas-studio/0006`。`ck2/0009`、`ck2/0100` 和 `tas-studio/0014` 是一组：换到新的 CK2 要的改动，少一个就编不过；`ck2/0097`、`0098`、`0099` 是同一次换的另外三处小改动，要排在 `0101` 前面。`ck2/0006`、`0106` 和 `tas-studio/0015` 是一组：换到新的物理要的改动。固定的库提交（`RECK2_COMMIT`）以最后打的 `tas-studio/0012` 为准。

目录里的全部补丁一起打在一份干净的检出上验过（2026-12-23）：都能打上，编得出来，37 份参考在关、`age`、`draws`、`skip`、`none` 五种开法下，各带和不带 `--kernels`，都和没打补丁的引擎逐字节相同；`--kernels-check` 比对核函数的链接，0 处不同。`ck2/0115` 和 `tas-studio/0013` 起 `none` 只答应结果相同，这一对和 `ck2/0116` 加上以后又都这样验过一遍，`none` 的 37 份结果相同。`ck2/0118` 加上以后，全部补丁又这样验过一遍；它后来又改过（倒数的写者），图体又接上了核函数，那以后重验的见 [`script-step5.md`](../docs/measurements/script-step5.md)。Linux x64（GCC）上五种开法各 37 份，带和不带 `--kernels`，也都相同。下面几样只在 SR01、HS01、HS12 三份上验，也都逐字节相同：`--lean` 不带核函数在 `age` 下（Windows），加 `--kernels` 在五种开法下（Windows 和 Linux x64，`none` 按结果比），CK2 的图解释器执行 0 次；`--script-image check` 加 `--kernels`，每个 tick 都和 CK 的对象一致（单独开、再加 `age` 是在 `0118` 以前跑的）；快照的退回再放（`--script-image on` 加 `--kernels`）只在 SR01 上跑过。凸包目录、逐脚本计时、`--script-notify-stats` 只和较早的几组补丁一起验过，没有带着现在的全部补丁重跑。

## 构建

在 BallanceTASStudio `0a5b6af` 的一份自己的检出里（带 `third_party/BallanceMMO` 和它的子模块、`third_party/SDL`，还有 `third_party/reCK2`：本仓库的一份克隆，构建按 `build_engine.py` 里的 `RECK2_COMMIT` 从里面取核函数的源码）：

```sh
cp RECK2/hosts/ck2/*.diff engine/patches/common/          # 0006、0009 替掉它自己的同名补丁，其余从 0097 起，排在它们后面
git apply RECK2/hosts/tas-studio/*.diff
cp RECK2/hosts/unwatched/*.h RECK2/hosts/unwatched/*.cpp engine/host/
cp RECK2/hosts/image/* RECK2/src/image/script_image.cpp RECK2/include/reck2/image/script_image.hpp engine/host/
git clone RECK2 third_party/reCK2                         # 引擎编译它里面的核函数和精简码库
# 每样输入取哪个提交，看 RECK2/sdk/inputs.txt；0015 把它带进 build_engine.py。克隆里有那个提交就行，不看检出的是哪一个
git clone --recursive -b feat/unpacked-files https://github.com/Swung0x48/CK2 third_party/CK2
git clone --recursive -b sdl https://github.com/doyaGu/VxMath third_party/VxMath
git clone -b x87-soft https://github.com/Swung0x48/BallanceMMO third_party/BallanceMMO-x87
git -C third_party/BallanceMMO-x87 submodule update --init --recursive submodule/Ballanced
python engine/build/build_engine.py --flavour x64soft --out OUT
```

**Linux 上** 命令一模一样，不用另设别的环境变量；系统默认的编译器比 GCC 13 旧，或者要换编译器，就设 `CC` 和 `CXX`（Studio 的容器里已经设成 GCC 13）。要 GCC 13 或更新、CMake 3.25 或更新、Ninja、Python 3、git（Studio 自己的说明）；这个无画面的引擎配置时关掉了 SDL 的画面和声音，编出来只依赖 glibc。编过的环境只有两个，Studio 的 Linux 构建容器和一台装齐了开发包的 Arch，没有在光有这几样的系统上试过。哪里验过什么（全文在 [`docs/measurements/script-ports.md`](../docs/measurements/script-ports.md)；Linux 的 WSL 三行里，AMD 的一行是主线上的全部补丁，另外两行是补丁 `ck2/0101`–`0107`、`tas-studio/0001`–`0005`；macOS 的一行是 2026-12-23 早些时候的全部补丁，没有 `0109`、`0112` 那两对）：

| 平台 | 编译器 | 编 | 跑 |
|---|---|---|---|
| Windows x64 | MSVC | 能 | 37 份参考，全部开法 |
| Linux x64，AMD 处理器（8845HS，WSL） | GCC 16.2 | 能，什么都没改 | 37 份参考，关、`age`、`draws`、`skip`、`none`，`age` 加空的和满的凸包目录，和 Windows 逐位相同；核函数关掉的五档也相同 |
| Linux x64，Intel 处理器（WSL） | GCC 13.4、GCC 16.2 | 能，补丁一处没改 | 37 份参考，关、`age`、`none`、`age` 加空的和满的凸包目录，和 Windows 逐位相同 |
| Linux x64，Intel 处理器（WSL） | Clang 23.1 | BallanceMMO 自己的一处要改一行（下面），补丁不用改 | 同上 |
| macOS ARM64（Apple M6） | Apple clang 21 | 能，什么都没改 | 37 份参考，关、`age`、`none`、`age` 加空的和满的凸包目录，和 Windows 逐位相同 |
| Linux ARM64 | Clang 23.1，在 x64 上交叉编译 | 同样改那一行，编得出、链得上 | **没有跑过** |
| Linux ARM64 | GCC | 没有试 | 没有跑过 |

**macOS 上** 只有最后一行的 `python` 要写成 `python3`（系统只带这个名字），别的一样，不用设环境变量；要 Xcode 的命令行工具、CMake 3.25 或更新、Ninja、Python 3.9 或更新、git。

- **Linux 上 Clang 编不过的那一处**（macOS 的 Apple clang 不报，不用改）在 BallanceMMO 的 `BallanceMMOCommon/include/game/sector_placement.hpp`，不在补丁里：`std::optional<job_state>::emplace()` 报“no matching member function”，大概是因为 `job_state` 带成员初始值、又定义在类里面，类没有结束以前 Clang 不认它的隐式构造函数 **[推]**。给它写一个 `job_state() {}` 就过，应当改在 BallanceMMO。在那以前：第一次编失败以后，改导出来的那一份 `OUT/src/BallanceMMOCommon/include/game/sector_placement.hpp`，再用同一条命令加 `--reuse-src` 接着编；不加的话源码会重新导出，改的就没了。
- 参考的比较在 Linux 和 macOS 上只有一处要放宽：`trace.txt` 是文本，Windows 写的行尾是 CRLF，比之前去掉。三个二进制文件逐字节相同。

播放器补丁一层叠一层，直接用上面的命令打；`git apply --check` 单独查 0001 以后的某一个，或者几个一起查，都会报错，不说明补丁坏了。环境变量见那个脚本开头的说明。`tas-studio/0011` 起，Windows 上不增量链接：CMake 默认的增量链接让每次函数调用多跳一次，脚本慢一成多，而重新链接只多不到 1 秒（[`script-kernels-ck.md`](../docs/measurements/script-kernels-ck.md)）。它把固定的源码导出到 `OUT/src`，依次打补丁，再把 `third_party/reCK2` 里固定的那个提交导出到 `OUT/src/reck2`，编出 `BallanceMMOSimTool`（64 位，x87 软件模拟，RelWithDebInfo）。

对照：`engine/tools/gate_host.py` 放全部参考 TAS；和没打补丁的引擎比时，`trace.bin`、`events.bin`、`level.bin`、`trace.txt` 逐字节相同，`done.json` 除了三个计时字段相同。

退出关卡再进一关的输入（第一关之后进第 1、2、5、6 关，各一份）也对过：打了补丁的引擎在 `--unwatched` 关、`age`、`none` 下都不崩溃，输出和没打补丁的逐字节相同。第二关里按键对不上，球反复掉下去直到游戏结束，没有过小节，也没有过关，所以这只说明再进一关和之后的几次重生没问题，不等于完整打过第二关。

播放器补丁原来打在 `12d05b1`（v1.12.1）上。v1.12.2 修了一个错：同一次运行里退出关卡再进一关，播放器还按旧的 CK 编号认地面、钢轨的组和推力块，碰到第二关的东西时可能崩溃，或者把接触的种类认错。引擎部分只改了 `studio_host.cpp`，引擎的固定版本和它自己的补丁都没动。补丁搬过来只变了行号，内容没变。没打补丁的新旧两个引擎在 37 份参考上逐字节相同，所以没有重新计时。

## 宿主声明四样需要

reCK2 自己的播放器（`own/`）没有档位。宿主在载入第一个文件以前回答四个问题：要不要画面（picture）、声音（sound）、镜头的位置（camera）、公用的随机数序列（random）。声明要的，和什么都不省的那次无头运行逐字节相同；球在每个 tick 的状态、事件、过关的时间，不管怎么声明都相同。能省的每一件工作是一张表里的一行，写着哪几样需要里有一样它就得做；表和顶替的函数在 [`own/host_needs.cpp`](own/host_needs.cpp)。

**省掉的有两种。** 一类积木块由别的函数顶替、一个根脚本不执行，是**编译遍**：登记在这个 `CKContext` 的修改表里（[`native-code.md`](../docs/spec/native-code.md) 第 9 节），在图读成精简码时起作用，块和图都不改，对象里看到的函数仍是文件里的。图片、声音文件的内容，三角形的次序，粒子，鼠标下面是什么，是引擎自己的活，在 context 里关掉。两种一起声明，只有整组：有一遍做不成，载入就停下，说出原因。

**四样不互相独立。** 引擎在一处（`host_needs::complete`）把带出来的补上，并说出原因：要画面就要镜头（画面从那里拍）和随机数（粒子照它摆）；要声音也要这两样（从那里听；放哪首音乐照它选）。

| 只要宿主要其中一样就照做 | 都不要时省掉的 |
|---|---|
| 声音 | 五种调声音的积木块；PlaySound 图里“哪个风扇在响”；脚本 Sound_Manager；声音文件的内容 |
| 画面 | 颜色、贴图、灯光、文字、影子、天空各种积木块；风扇转子和闪电球的转动、缩放；脚本 P_Extra_Life Anim Script；图片文件的内容；为显卡重排三角形；粒子只留剩下的寿命；每帧找鼠标下面是什么 |
| 镜头 | 镜头跟着球走 |
| 画面、随机数 | 粒子整个不要；只做粒子的九种脚本 |
| 声音、随机数 | 脚本 Music_Manager |
| 画面、声音、随机数 | 脚本 Gameplay_Blitz、Ball_LightningSphere |
| 四样里任何一样 | 脚本 Ball_Shadow、Gameplay_Sky：它们造对象，不执行的话以后的对象编号就变了 |

**选项：** `--needs camera+random`，几样用 `+` 连起来；一样都不要写 `nothing`；不给就是四样都要。几种常用的有名字，名字只是名字：

| 名字 | 需要 | 门槛 |
|---|---|---|
| `client` | 四样 | 有 |
| `timeline` | camera+random | 有 |
| `simulation` | random | **没有** |
| `replay` | 没有 | 有，按结果 |

别的组合都能声明，但没有进门槛。脚本库的头和清单里写着这个集合（`needs camera+random`）和实际做了的修改（`edits`、`passes`），有一样不同的库会被拒绝，并说出原因。宿主的 `CompiledBehaviors` 里直接放它声明的那一组的库；一次编译几组时每组一个子目录，用哪个由宿主选。做这些库是一条命令，不用玩：`reck2_aot --game 游戏目录 输出目录 --needs client,timeline,replay`，每组在 `输出目录/<集合>` 里；宿主做的图上的修改用 `--edits` 说（[`native-code.md`](../docs/spec/native-code.md) 第 4 节）。没有随机数时不能用 `--tas-orig-random`：那时球的碎片照公用的序列飞。

**BallanceMMO 的服务器房间**可以声明不要随机数。物理会话里爆炸碎片的随机数来自它自己的、每个世界一份的发生器，关卡里没有别的玩法取公用的序列（BallanceMMO 的主会话 2026-12-25 读代码的结论，只直接量过第 6、8 关和试验场）。三个条件：
- Ball_Explosion_Wood、Paper、Stone 里的 Random 块留在那个发生器上，不并回公用的序列。
- “不要”只指取数。对象照样造、编号照样分，所以房间至少要声明一样，例如 `camera`：四样都不要时，Ball_Shadow 和 Gameplay_Sky 也不执行。
- 自己做的地图可能让 Random 决定玩法。没有声明随机数时，每载入一个文件，用到 Random、Random Switch 或随机的参数运算、又不在已知名单里的脚本，日志里各有一行。积木块 Op 在设置里选的运算不查。

**脚本是按名字认的**，带 `*` 的几行看名字怎样开头：自己做的地图如果给球要用的脚本起了这样的名字，要声明那一行的需要。Push Button 和 Drag'n'Drop 要知道鼠标下面是什么，用到它们的地图要声明画面。

C++ 接口是 [`own/host_needs.h`](own/host_needs.h)：`complete` 补全，`declare(context, needs, changes, say)` 在载入第一个文件以前每个 CKContext 调一次，编译遍加进 `changes`，引擎的活在 context 里关掉。

在图上改的三处不属于需要，登记在 [`own/script_edits.cpp`](own/script_edits.cpp)：播放器的热修复、爆炸脚本的随机数、回放 TAS 前的旧式修改。

## 对照播放器的几档

这一节、开头说的几种开法和平台表、下面的补丁，说的都是冻结的对照播放器（`ck2/`、`tas-studio/`、`unwatched/`）：`--unwatched` 和它的几档只有它有，reCK2 自己的播放器不认。`docs/measurements/` 里 2026-12-25 以前的页和 `docs/impl/script-goal.md` 用的也是它的这些名字。

宿主自己选，默认是第一档。后面几档只给没有画面、没有声音的宿主；选了就不能改回来，快照只在同一档之间存、退。`age`、`draws`、`skip` 的输出和关着时逐字节相同；**`none` 是回放档，只答应结果相同**。

| 档 | 留着什么 | 拿掉什么 | 谁能用 |
|---|---|---|---|
| 关（不给 `--unwatched`） | 全部 | 什么都不拿，和没打补丁的引擎逐字节相同 | 真实游戏、看画面的宿主，以及任何宿主 |
| `age`（0103） | 每个脚本照跑；粒子的随机数、出生、寿命 | 只画画、只出声的积木块；粒子的位置、颜色、大小 | 没人看、没人听的宿主。公用随机数和原版一致，`--tas-orig-random` 也能用 |
| `draws`（0109） | 同 `age`，但每个粒子只留剩下的寿命 | `age` 拿掉的，加上粒子本身 | 同 `age` |
| `skip`（0112） | 同 `age`，另外两个脚本除外 | `age` 拿掉的，加上：Sound_Manager 和 P_Extra_Life Anim Script 整个不执行，每帧不再找鼠标下面是什么 | 同上，而且宿主自己也不读这两个脚本写的东西（声音在不在放、加命球的影子显不显示），也不看 Ball_LightningSphere 活动到什么时候，没有鼠标 |
| `none`（0103，0115 起是**回放档**） | 决定回放结果的东西：玩法脚本、物理、决定按键往哪推的 Cam_OrientRef | `skip` 拿掉的，加上：其余只画画、只出声的脚本整个不执行；粒子和它们的随机数；镜头跟着球走；图片和声音文件的内容 | 只要一份 TAS 的结果的宿主：回放、验证、批量试跑。不能和 `--tas-orig-random` 一起用 |

各档的时间在 [`docs/measurements/script-tiers.md`](../docs/measurements/script-tiers.md)，那里的 `none` 是成为回放档之前的。`skip` 是 `age` 往前一步，`none` 又是 `skip` 往前一步。

**`none` 答应的结果：** 每个 tick 球的位置、朝向、速度、是哪个球；过小节、掉球、变球、加分、加命、过关、游戏结束各在哪一帧；分数、命数、过关的时间。用户 2026-12-23：“把none搞的更激进一点，弄成ballance-tas那种，不要多余的工作”。

**不再答应的：** 镜头在哪里、看着哪里，任何画出来、听得到的东西，粒子，只用来看的对象，以及和别的档一样的随机数序列。所以 `none` 不再和关着时比完整状态；比的是结果，用 [`tools/replay_diff.py`](tools/replay_diff.py)，哪些字段不算结果、为什么，是它开头的一张表。参考 TAS 上实际只有镜头的位置和方向两个字段不同。

**哪些宿主不能用 `none`：** 有画面或声音的；要看镜头的（TAS Studio 的时间线画面）；玩法会取公用随机数的（没有照 TAS 改过爆炸脚本的游戏）。BallanceMMO 不在内：它的爆炸脚本用自己的随机数，见上一节。脚本是按名字认的，名字要整个相同，只有表里带 `*` 的四行（加分球的光点和闪光、火焰）看名字怎样开头：自己做的关卡如果给球要用的脚本起了这样的名字，它就不会执行，这样的关卡要用 `age` 或 `draws`。

C++ 接口是一个函数 `unwatched::install(context, tier)`，每个 CKContext 调一次，状态都在那个 context 的管理器里。

## 补丁

### 0009、0097–0100、`tas-studio/0014`：换到新的 CK2 和 VxMath

CK2 用上游 `sdl` 分支的头（2026-12-26 起是 `9bce1a6`，我们提的五个 PR 都在里面），加一个提交：从宿主的存放处读解开的文件，在 `Swung0x48/CK2` 的 `feat/unpacked-files` 分支。VxMath 就是上游 `sdl` 的头，没有我们自己的提交了。其余的外部输入也都在上游 `sdl` 的头上（2026-12-26）：参数运算、插件、输入和声音原样用；积木块、渲染引擎和 Player 各在 `Swung0x48` 的分支上另加几个提交——积木块是按 2002 年 DLL 算的 TT Extra 和我们的物理，渲染引擎是用 2002 年 x87 函数算的 `SetOrientation`、`GetScale` 和不回写局部矩阵的 `SetPosition`，Player 是字符串参数的长度。BallanceMMO 和 BallanceTASStudio 固定的版本没有动，所以要的改动都在这里：

- **`tas-studio/0014`**：快照读写对象表，改成走 `CKObjectManager` 的函数。新的 context 有自己的一串随机数，用时间作种子；播放器像对 C 库的那一串一样给它固定的种子（新播放器在 `own/0001`）。积木块也从这一串取数；它的状态快照里有。
- **`ck2/0009`**：Studio 自己的 `0009` 在新的 CK2 上重做的一份，文件名相同，拷过去就替掉它。另外多两个函数，`MoveSlot` 和 `ReserveSlots`：对象表在新的 CK2 里是私有的，一格除了对象还有它的寿命号。
- **`ck2/0100`**：BallanceMMO 的无画面构建接上游的 RenderEngine 和 Player。渲染引擎的几个光栅器换了名字，照新名字关掉；Player 的源码多要两个文件，生成的头改了名；Player 新加的生命显示修正关着：原版没有，而且它改脚本算出的值。
- **`ck2/0097`**：比对象编号宽的局部参数（64 位程序里的指针参数）按对象读写时只动编号，其余清零。上游还没有。
- **`ck2/0098`**：只在量时间的时候读时钟（`CKProfileTimer`）。上游还没有；`ck2/0102` 是物理里的同一件事。
- **`ck2/0099`**：BallanceMMO 按旧名字 `XDeterministicQSort` 叫 VxMath 的排序，上游只有 `XSort`，次序相同。BallanceMMO 改了名字就去掉。

CK2 要 CMake 3.25 或更新，GCC 下它给用到它的每个目标加 `-fno-devirtualize`。

**结果和换以前的不全相同**（2026-12-24，Windows 和 Linux 各一遍）：37 份里 15 份逐字节相同，22 份不同；两个系统之间 37 份逐字节相同，各档之间也和换以前一样。22 份的不同都来自上游的一处改动：数组释放自己的参数时把对象编号还回去（`cdb8d18`），原版 CK2.dll 的那五处也是这样。单独把它撤掉，37 份又全部和现在的参考相同（Windows，`age`）。计分的 32 份里没有一份改变结束的帧和分数；11 份只有名字表的次序不同，8 份在轨迹为每个接触记下的数据里不同（对方物体的世界矩阵、接触的数值最多差 4e-16，或者对方在名字表里的序号变了；球不变），其中 3 份连名字表的次序也不同；不计分的 HS09、HS13、SR08 走法变了。参考因此换了一组，逐份见 [`new-ck2-references.md`](../docs/measurements/new-ck2-references.md)；一棵树按哪一组比，由 [`tools/reference-set.txt`](tools/reference-set.txt) 说。下面各节里“37 份逐位相同”都是换以前按旧的一组验的。

### 0006、0106、`tas-studio/0015`：换到新的物理

BallanceMMO 也用本仓库自己选的提交，`x87-soft` 分支的 `34a6921`（物理是 `bmmo-x87-soft` 的 `91aabea`）；BallanceTASStudio 固定的版本没有动。那里的物理用双精度算 x87 的结果，每次附一份证明，证明不了才退回 80 位的软件模型；VxMath 只有四个函数这样做：求逆、两个有向盒是否相交、`Magnitude` 和 `Normalize`，是我们加在上游的头上的；盒相交在这之前还有一遍单精度的，带余量，离接触不够远的才往下走。模型是 libx87，整个引擎只编一份：VxMath 的子模块。x64 上物理在程序启动时查一次处理器：有 AVX2 和 FMA 就用它们算乘积的余数、一次算几个分量，没有就走普通的双精度代码，两条路给出同样的结果；环境变量 `IVP_X87_PORTABLE` 设成任意值，就强制走普通的那条（只在 x64 上，程序启动时读一次）；门槛的 `portable` 一行用它放 37 份（[`own-player-gate.md`](../docs/impl/own-player-gate.md)）。TT Extra 按 2002 年的 x87 代码算也进了那里，四处遇到 NaN 时照原版走：两处测距、拉回半径 2，还有飞开的计时（计时是 NaN 就结束飞开）。

- **`tas-studio/0015`**：`build_engine.py` 按 [`sdk/inputs.txt`](../sdk/inputs.txt) 取每一样外部输入，不看 BallanceMMO 和它的子模块记着的提交。补丁的最后一段就是那张表的副本，由 `python sdk/inputs.py` 写，不手改；`sdk/engine.py` 编新播放器前核对两份相同，也核对表里的 Ballanced 就是 BallanceMMO 要的那个、积木块里的物理就是它要的那一份：只改 BallanceMMO 那一行会编出旧的物理，而参考照样全部相同。每个提交从第一份有它的克隆里拿：`third_party/<名字>`（BallanceMMO 的叫 `BallanceMMO-x87`），上一级克隆里的子模块，`BallanceMMO-x87` 里的，`BallanceMMO` 里的；都没有就报出名字停下。表里的提交写进构建编号和源码的戳。Studio 自己的 `0002` 就是搬进 BallanceMMO 的 TT Extra，不再打。`--plain` 不变。
- **`ck2/0006`**：Studio 自己的 `0006`，取它 `56ebf5d` 的一份，文件名相同，拷过去就替掉旧的；只有 TT Extra 的一行判断和上下文不同。
- **`ck2/0106`**：核函数没有动，跟着 `Extra.cpp` 新的样子重做。核函数遇到 NaN 时本来就这样走：NaN 的点、NaN 的界限、NaN 的长度各试一次，24、53、64 位下都和块现在的代码逐位相同。原来的 `ck2/0117`（MSVC 逐个成员复制软件 x87 的 10 字节数）那边已经有了，去掉了；量的数留在 [`script-float80.md`](../docs/measurements/script-float80.md)。
- **自检：** CMake 变量 `IVP_X87_CERTIFICATES`，`ON`（默认）、`OFF`、`COUNT`、`CHECK`。`CHECK` 把物理里每个走快路径的结果和 80 位模型比，不同就中止；只对 64 位目标有效，不管 VxMath 的那四个函数。开着 `CHECK` 的新播放器（完整的游戏，带核函数）把 37 份在 Windows 和 Linux 的 x64 上各放一遍，没有中止，输出和参考相同；设上 `IVP_X87_PORTABLE` 又各放一遍，也一样（2026-12-25）。

**结果没有变（2026-12-24，Windows MSVC 14.44 和 Linux GCC 各一遍）[测]：** 37 份参考在五档、带和不带核函数、再加核函数的核对，都和换以前的那一组参考（`2026-12-24`）逐字节相同，`none` 照它自己的规则只比结果；带精简码的五档在 SR01、HS01、HS12 上也相同。核函数回答的次数和换以前一样（Windows 80,280,841，Linux 80,495,529）。六个引擎同时放完 37 份，Windows 上一行从 25–27 秒到 14–16 秒，Linux 上从 30–36 秒到 18–22 秒（门槛的墙上时间，含载入，不是计时）。换到现在这个提交（2026-12-25）以后又各一遍，仍然全部相同，次数也一样。

新播放器用同一张表。换一样输入只改 `sdk/inputs.txt` 的一行，再跑 `python sdk/inputs.py`；库自己的构建和 `src/ck`（CI 也是）也读这张表。mimalloc 不是谁的子模块，`sdk/engine.py` 把它放到表里写的位置。libx87 不在表里：编引擎时 `sdk/engine.cmake` 把 VxMath 那个提交带着的 libx87 交给 reCK2 的库（`RECK2_LIBX87_DIR`），整个引擎只有这一份，不用核对；库自己的构建和测试用子模块 `third_party/libx87`。VxMath 换了 libx87 的提交，子模块也跟着换，测试才测的是同一份。

**内存由宿主程序选，不由引擎选。** C++ 的 `new` 和 `delete` 一个程序只有一份，所以引擎不带自己的分配器。我们自己的程序（播放器、`reck2_aot`、`ck_graphs`）默认用 mimalloc，构建选项 `RECK2_ALLOCATOR=system`（`sdk/engine.py --allocator system`）换回系统的，两种结果相同；写在 [`sdk/allocator.cmake`](../sdk/allocator.cmake)。`ck_load` 总是系统的，要和参考的那一个比。BallanceMMO 那样的宿主给自己的进程选什么都行，脚本库跟着它：库的 `new` 和 `delete` 经引擎的表去程序那一份（[`native-code.md`](../docs/spec/native-code.md) 第 4 节）。只换 `new` 和 `delete`，不换 `malloc`：MSVC 上换 `malloc` 要在每个程序旁边放两个 DLL，这样三个编译器的做法也一样。播放器用的是哪一种，日志的 `new and delete:` 一行和 `done.json` 的 `allocator` 都说；比较结果的工具不看这一项。

### 0120：x87 控制字只有一份

VxMath 换成上游的头（提交和我们加的见 [`upstream.md`](../docs/impl/upstream.md)）。它从控制字读精度，默认是线程真的那个控制字，只在 x86 上有，快照也不存它。引擎的 x87 是模拟的，精度存在物理引擎里（`IVP_X87_Control`）：第一次建凸包时升到 64 位、换关时重设、快照存和恢复，都是改那一份。所以让 VxMath 来问它，不在每个改动的地方再通知一次：我们给 VxMath 加了选项 `VXMATH_HOST_FPU_CONTROL_WORD`，打开时它不带自己的取和设，由 `cmake/x87/x87_context.cpp` 定义，直接读写物理的那一份。这样 Windows、Linux 起步相同，恢复快照以后和原来那次算得相同，也没有第二份要对齐。两个播放器都打这个补丁；物理不用 x87 时（`BMMO_PHYSICS_X87=OFF`）选项不开。保证两边连着的是链接这一步：选项打开以后 VxMath 里没有这几个函数的定义，少了 `x87_context.cpp` 就链接不上 [推，读代码]。参考相同不能证明它：没有这个补丁时 37 份在 Windows 上也全部相同。

### 0101 script-profile：脚本阶段的计时

- **开关：** 播放器的 `--script-profile total` 或 `--script-profile scripts`，结果写到 `OUT/script_profile.json`。不给就是关。
- **`total`：** 每个 tick 把 CK2 自己一直在量的 `TotalBehaviorExecution` 加起来，不多读一次时钟。总数用这个。
- **`scripts`：** 另外量每个根脚本每次执行，并把其中建凸包、载入文件的时间分出来。每次执行多读两次时钟，一次落在脚本自己的时间里，另一次和记账落在脚本以外。播放器量出读一次要多久（`clock_read_ns`），`tools/` 里的两个工具从每个脚本里按执行次数减掉。
- **“建凸包”** 是物理管理器拿到一块碰撞面所花的全部时间：算，或者从记忆、从盘上取（打了 0107 以后；以前只是 `CKIpionManager::BuildCollisionSurface`，找记忆不算在内）；**“载入文件”** 是 `CKContext::Load`，含解析和建对象，不只是读盘。两者都只算根脚本执行期间的。
- **分两段报：** `hidden_ticks` 是发出载入消息以后、第一帧输入之前的 34 个 tick；`frames` 是有输入的帧，载入关卡在这一段里。
- 计时放在“逐个对象执行”的循环里，不在 `CKBehavior::Execute` 里：根脚本里再执行别的根脚本时，时间算在外层，各项相加不会重复。
- 状态属于宿主给的那个 `CKScriptProfile` 对象，每个 `CKContext` 一个指针，放在原有字段后面（2002 年的 DLL 把前面的偏移编死了）。
- 关着时的代价：每个根脚本执行、每个 tick、每次建凸包、每次载入各多一次空指针判断。

```sh
BallanceMMOSimTool --studio-host --batch --tas RAW --level N --root GAME --out RUNS/x-SR01-total-r1 --script-profile total
python hosts/tools/script_times.py RUNS x SR01 --roots 40
python hosts/tools/compare_scripts.py RUNS x --clocks       # 只要载入、重置、放三个时钟，和 ballance-tas 的并排
python hosts/tools/compare_scripts.py RUNS x --rows 30      # 实际和统一口径两个数，和 ballance-tas 自己的逐脚本输出并排
```

哪个脚本算进哪一类只写在 [`tools/script_groups.py`](tools/script_groups.py) 一张表里，每行带理由；表里没有的列为 `not classified`，不算进统一口径。

### 0102 clock-only-when-profiling：只在量的时候读时钟

CK2 里的那一半现在是所用的 CK2 提交自带的，补丁里只剩物理的两个计时。原来每个行为、每个参数运算每执行一次都读两次时钟，没人看也读。改成只有打开 CK2 自己的 profiling（`CKContext::EnableProfiling`）时才读。没有另外的开关，**打上就一直生效**，和 `--unwatched` 无关。

改的只有这些时间值本身：不开 profiling 时，各行为的 `m_ProcessingTime` 和物理的两个计时停在 0。游戏里读得到它们的只有 Exit Level 里的 Get Profiler Values（输出 HasPhysicsTime、DePhysicalizeTime）；两个输出各写进一个局部参数，没有任何输入读它们。它们是墙上时间，原版每次运行也不同。37 份参考的输出逐字节不变。

### 0103 unwatched：没人看、没人听

- **开关：** 播放器的 `--unwatched age`、`draws`（0109 起）或 `none`（只用于 `--batch`）。不给就是关，一个积木块也不换，参考 TAS 的输出和没打补丁的引擎逐字节相同。
- **做法：** 脚本一个不少地照跑，只把“只画画、只出声”的积木块换成什么都不做的替身：端口、输出、在哪一帧输出、在哪一帧结束都照旧。没有目标或对象时也一样，只是不返回原来的错误码；CK2 只看返回值里“下一帧还要不要跑”那一位。用 CK 自己的 `CKBehavior::SetFunction` 换，不改 CK2；在一个管理器的 `PostLoad` 里做，那时所有积木块的载入回调都跑完了，以后再载入的文件也会经过这里，拷贝出来的积木块带着替身。每次只看上一个文件以后新造的积木块：CK 按造的次序列出对象，寿命号一个比一个大，从后往前看到看过的就停；表里的 `only` 说过不的那几个每次再问，因为脚本可能给了它们别的目标。跑完时 `missed` 把全部积木块再对一遍，漏了的日志里会说。
- **一张表：** [`unwatched/unwatched_blocks.cpp`](unwatched/unwatched_blocks.cpp) 的 `kTable`，每个积木块一行；玩法也用到的块写明只在哪几个脚本里换。端口行为和 Virtools 自己的 `Nop` 一样的，直接用 `Nop` 注册的函数；其余三个替身：
  - `nop_on_target`：没有目标时照原版什么都不做、输入也留着，有目标时同 `Nop`。
  - `work_when_triggered`：有输入的那一帧交给原来的函数（输出、第一次要建的对象都在那一帧），中间的帧只表示“还在跑”。原版会自己停下的情形（没有目标、对象没了、脚本停用后天空的实体没了）也交给原来的函数。天空的实体从 BallanceTASStudio 补丁 `0009` 的 `BtsSkyGet` 查。
  - `no_particles`：粒子块开着就一直开着，一关就结束，没有粒子。
- **粒子三档**（中间一档 `draws` 在 0109）：
  - `age`：粒子块照跑，取随机数、出生、寿命、结束的那一帧都和原版一样，只是粒子不动、不变色（`ParticleManager::SetUnseen`）。
  - `none`：一颗粒子也没有，不取随机数（它还去掉别的，见 0115）。回放 TAS 时球不受影响：播放器照 TAS 的做法改过三个变球爆炸的脚本，TAS 模式下没有爆炸，它们一个随机数也不取，所以没有哪个玩法脚本用到公用的随机数。只有同时给 `--tas-no-legacy`（不做那处改动）和 `--tas-orig-random`（爆炸改用公用的 `rand()`）时，爆炸才和粒子共用随机数，那是为了检查取数次序造出来的开法；这时播放器拒绝 `none`，用 `age` 或 `draws`。
- **宿主自己的块：** `ParticleManager` 认粒子块改看原型的函数，不看当前的函数，快照才认得出换了替身的粒子块。
- **快照：** 同一档之间照常存、退。别的档存的状态，引擎当成别的引擎的状态拒绝，什么都不动。

看过、没有换的：

| 积木块 | 为什么 |
|---|---|
| Wave Player | 平时每帧只问一句放完没有；没有声卡时原版已经不干别的。什么时候结束取决于声音对象 |
| TT Set_2DSprite | Gameplay_Energy 的 Move LifeEnd 会把精灵的位置读回来 |
| Set Position、Rotate（表里没写的脚本） | 移动的是别的对象，没有证明只有画面用 |
| Set 2D Material、Set Fog、Set Alpha Test、Set Material Z Buffer、载入贴图和声音、Position On Curve、Planar Filter、Text Display | 整局只执行几次 |
| Show、Hide | 显不显示会被别的块读 |
| Op、Test、Calculator、Bezier、Interpolator、Per Second、Sequencer、Parameter Selector、Get Cell、PhysicsCollDetection、PhysicsContinuousContact、TT SpeedOMeter、TT_LinearVolume、TT_GetSoundProperties、TT Extra | 算出数来给图用，哪怕最后只有声音用它 |

### 0112 unwatched-skip：整个脚本不执行

- **开关：** 播放器的 `--unwatched skip`。不给就什么都不变。
- **不执行的脚本：** [`unwatched/unwatched_blocks.cpp`](unwatched/unwatched_blocks.cpp) 的 `kSkipped` 里没有标 `replay` 的两个：**Sound_Manager**（滚动声、碰撞声、各种音效）和 **P_Extra_Life Anim Script**（加命球上下浮动、发光、影子）。进这张表要同时满足：它写的东西没有表外的脚本读，除非读的那个脚本自己的输出哪里也不去；不取公用随机数；不发消息、不启动别的脚本；不建也不删对象。逐个脚本的检查在 [`docs/measurements/script-strip.md`](../docs/measurements/script-strip.md)。
- **做法：** 文件载入后给这两个脚本做记号（行为标志里的一位 `CKBEHAVIOR_SKIPPED`，拷贝会带着，存进文件、从文件载入时去掉），CK2 的 `CKBeObject::ExecuteBehaviors` 碰到有记号的就跳过，每个活动脚本多看一位。脚本照样被激活、停用、重置，留在它原来的各个列表里；主人也照样留在活动对象表里、位置不变，别的脚本的执行次序才不变。
- **和 `age` 比，CK 的对象里不同的：** 全部列在 [`unwatched/state_exceptions_skip.txt`](unwatched/state_exceptions_skip.txt)：
  - 两个脚本自己的积木块、连线、参数停在载入时的样子。Sound_Manager 不再等消息，也不在球和木板上挂碰撞监听。
  - 它播的声音在不在放、放到哪：滚动声，和过小节、变球、掉落、加命等音效。
  - 加命球影子的显示标志，和渲染器里的显示次序。
  - Ball_LightningSphere 活动得更久：它等 Misc_Lightning 放完，`skip` 里没有人去停这个声音。多出来的时间它只是每帧再问一句，没有东西读它。
- **鼠标：** `CKFontManager` 每帧在全部 2D 对象里找鼠标下面的那个，结果只有 Push Button 和 Drag'n'Drop 两种积木块读，游戏里一个也没有。`SetNoMouse` 之后不找，答案总是“没有”。自己做的关卡要是用了这两种块，就别用这一档。
- **快照：** 同 0103，别的档存的状态会被拒绝。

### 0115 replay-tier：`none` 只算回放要的

- **开关：** `--unwatched none`。去掉了什么、每样多少时间、怎么验的，在 [`docs/measurements/script-replay-tier.md`](../docs/measurements/script-replay-tier.md)。
- **不执行的脚本：** `kSkipped` 里标了 `replay` 的十几个（音乐、球影、天空、闪电球、打雷、加分球和加命球的粒子、火焰、风扇的转子和粒子）。记号和 0112 是同一个，脚本仍然留在 CK 的活动列表里，别的脚本的先后次序不变。它们停用、重开时照旧。
- **三个积木块，** 在 `kTable` 里各一行，标着 `replay`：粒子块（原来就有）；目标是一个相机的 TT Set Dynamic Position，接到 On 只回答 On，不再每帧跟着球；名叫 PlaySound 的图里的 TT Scaleable Proximity（问哪几个风扇离球近、该响），永远不响。同一种块也把球拉向变球台、把 Cam_Target 拉向球；那几个不换，还是自己的函数，所以 `--kernels` 下照样由核函数答（换过函数的块没有核函数）。目标是不是相机，每载入完一个文件问一次（表里那一行的 `moves_camera`）：启动时第一次问，镜头的目标还是空的，下一次才认得出，那时换，在镜头第一次开始跟之前。
- **图片和声音的内容（补丁本身）：** `CKContext::SetNoMedia(TRUE)` 以后载入的图片和声音，对象和文件名都在，内容不读：图片没有大小，声音是一段空白。默认关。
- **快照：** 同 0103，别的档存的状态会被拒绝。

### 0116 no-lookup-every-frame：宿主不再每个 tick 按名字找脚本

不分档，结果逐字节相同。无头引擎原来每个 tick 把所有脚本的名字比一遍，看 Gameplay_Ingame 开始了没有，没开始就把爆炸脚本里的 Random 块再换一次。换的块只会从文件里来，所以现在改成每载入完一个文件做一次（一个管理器的 `PostLoad`），平时什么都不查。

### 0104 extra-rotation-memo：加分球记住上一次的旋转矩阵

TT Extra 没被碰到时，每帧为 6 个小球各算一次旋转矩阵，用软件模拟的 `fsin`、`fcos`；帧长不变，矩阵就不变。现在每个小球记住上一次的矩阵，输入一样就直接用。没有开关，**打上就一直生效**；`--no-extra-x87` 走的是另一条路，用不到它。

- **按什么找：** 算矩阵用到的全部输入，按位比：角度、轴的三个数、x87 的精度和舍入方式。这是读本来就要用的输入，不是核对一条假设。不用 float 的 `==`。
- **记在哪：** 小球的链表节点里，每个积木块自己一串，没有全局变量，不同的 `CKContext` 之间不共用。
- **存、退、拷贝为什么弄不错它：** 输入和矩阵总是一起写，全部输入按位对得上才用，而矩阵只由这些输入决定；所以不管节点是留下的、拷贝来的还是退回以前记的，用到的矩阵都是对的。它不是状态：快照只读写节点原有的四个字段（`TTExtraListGet` / `TTExtraListSet`，没有改），不存它，新建的节点是空的。拷贝积木块时，通常 CK 随后发 `ATTACH`，块重新建链表；对错不靠这一点。
- 位置每帧都变，所以旋转本身、拉回半径 2、测距照算。

量到的数和怎么证明的在 [`docs/measurements/script-step1b.md`](../docs/measurements/script-step1b.md)。编译器的通用规则以后拿没改过的块做题：不打这一个补丁就是；0106 叠在它上面，要一起拿掉。

### 0106 x87-kernels：两个积木块的 x87 算术用普通浮点算，每次自己证明

TT Set Dynamic Position 和 TT Extra 照原版的 x87 逐位算，原来全靠软件模拟。这一片给五个公式各写一个 double / float 的核函数：算出结果，同时证明 x87 会给出同样的位；证明不了的那一次用软件模拟重算。所以结果总是逐位相同，在 x64 和 ARM64、MSVC、GCC、Clang 上是同一份源码。默认开，运行时没有开关。它改的是 0104 之后的 `Extra.cpp`，要先打 0104。

**同一个编号和名字，内容整个换过：** 2026-12-22 的头一版是五个 MASM 小函数，只有 Windows x64 能用；`.asm` 和 CMake 里找 `ml64` 的那一段都去掉了。

- **五个公式：** 跟随（Set Dynamic Position 的三个坐标）；加分球没被碰到时的旋转和拉回半径 2；被碰到以后的飞开、追球；测距（决定有没有碰到，追球时每步都问）。
- **文件：** `BuildingBlocks/X87Kernels/x87_kernels.h` 只有块要调用的五个函数；`x87_kernels.cpp` 里每个公式写三遍：软件模拟（从两个块里搬来，运算和次序不变，是标准答案，也是退路；只改了遇到 NaN 时的两个比较，见量数那一页）、64 位控制字的、24 位控制字的。为什么是对的写在代码旁边，推导的全文在量数那一页。
- **什么时候用核函数：** 线程的 x87 设置是 64 位或 24 位、就近舍入，而且线程的普通浮点设置也是就近舍入、不把非规格化数当零、浮点异常全屏蔽（x64 看 MXCSR，ARM64 看 FPCR）。两样每次都读，不符合就走软件模拟。
- **编译选项：** 这个文件不能合并 `a × b + c`，也不能 fast-math。它自己是一个静态库 `bmmo_x87_kernels`，`cmake/BallancedHeadless.cmake` 给它加 `/fp:precise` 或 `-fno-fast-math -ffp-contract=off`，排在全局选项后面；MSVC 上文件里还有一行关掉合并的声明；编译器自己说开着 fast-math 时，核函数不编进去。
- `-DBMMO_X87_KERNELS=OFF` 只用软件模拟，结果相同，给对照用。用了哪一种，配置时打印一行。
- **在 Linux x64 和 macOS ARM64 的引擎里也验过：** 编进核函数的那一种，每次都和模型比，次数和退回的次数同 Windows 完全一样；`OFF` 的也过了参考。
- `--no-extra-x87` 走的仍是 TT Extra 普通浮点的那条路，和这里无关；Set Dynamic Position 不受它管。

量到的数和怎么证明的在 [`docs/measurements/script-x87-kernels.md`](../docs/measurements/script-x87-kernels.md)。

### 0107 hull-cache：凸包算一次，存在盘上

- **开关：** 播放器的 `--hull-store DIR`（批处理试过；TAS Studio 连着用走同一段代码，没有单独试；目录没有就建）。不给就和以前一样，什么都不读不写。2002 年的物理 DLL 自己算凸包，两个一起给会被拒绝。
- **存什么：** 物理给网格算出来的每一块碰撞面一个文件，凸的、凹的都存，菜单里就建好的那些也存。只有用几个球拼出来的碰撞面不存，它没有网格，参考里也没有。一关 114 到 141 个文件，2.0 到 9.9 MB；十三关合起来 632 个文件，42.8 MB。
- **怎么找：** 文件名是全部输入的哈希，**打开以后再把全部输入逐字节比一遍**：格式版本、引擎构建号、缩放、当时的 x87 精度和舍入、每个网格的顶点位置，凹的网格再加面。只和构建号不同的引擎同用一个目录没有关系，各存各的；换了引擎版本，第一次载入重算。构建号由固定的源码、补丁和构建配方算出；**换了编译器，或者直接改了导出的源码再增量编译，构建号不变**，这时要换一个空目录。
- **不用它的时候：** 文件缺了、断了、多了一个字节、坏了、是别的输入的，都当作没有，现算一遍，再用好的换掉它。校验和从输入接着算到碰撞面，所以别的凸包接在对的输入后面也认得出；连校验和一起伪造的认不出，这只是本机的缓存，不防这个。写不进去也只是下次再算。
- **几个引擎同用一个目录：** 先写在旁边，写完再改名，读的人看不到半个文件；两边同时写同一个，内容相同，谁先谁后都行；别人正开着那个文件时改名会失败，不计入“存了几个”，所以取的加存的可以比凸包总数少。引擎中途被杀会留下一个 `.part`，没有人读它。没有引擎在跑时可以随时把目录清空；旧版本引擎的文件不会自己消失。
- **Linux 和 macOS ARM64 上** 用法相同，算出来的 632 块碰撞面和 Windows 的逐字节相同。Linux 上文件名也相同；macOS 上构建号另是一个（Studio 把它给 SDL 打的补丁也算进去），所以文件名和文件头不同，两边的目录不能互相取用。
- **x87 精度：** 原版第一次算凸包会把线程的精度提到 64 位，以后不降。从盘上取到时在同一处照样提，和进程内的记忆一样。
- **和进程内的记忆（BallanceMMO 的引擎改动 #24）：** 键是同一个（多了网格的个数和面），放回去的办法也一样。凸的先问记忆，再问盘，再算；凹的不进记忆，和以前一样。
- **状态在哪：** 目录和三个计数在宿主的一个 `PhysicsHullStore` 里，物理管理器只拿着指针；没有全局变量。运行结束时在标准错误里报取了几个、存了几个、几个不能用。

量到的数和怎么证明的在 [`docs/measurements/script-step9.md`](../docs/measurements/script-step9.md)。

**新播放器**（`own`）不给选项也读程序旁边的 `reck2-hulls`，由印模块的运行装满；它把凸包放在一个包里，不是一块一个文件，键和核对的办法不变，也不读这里的文件（`sdk/patches/0129`、`hosts/own/kept_stores.h`）：[`own-player-gate.md`](../docs/impl/own-player-gate.md)“现成的凸包”。

### 0109 particle-draws：粒子只留下取随机数和结束的那一帧

- **开关：** 播放器的 `--unwatched draws`（`tas-studio/0007`）。介于 `age` 和 `none` 之间：别的积木块照 `age` 换；粒子块取的随机数、次序、输出和结束的那一帧都和 `age` 一样，但不再有粒子，每个粒子只记还剩多少寿命。**不是默认**，要满足什么才能当默认写在 [`docs/measurements/script-particles.md`](../docs/measurements/script-particles.md) 末尾。
- **没有重写粒子系统。** 块还是原来的函数，发射间隔、一批几个、什么时候结束都走原来的代码；只在发射器里两处换掉：出生时按原来的次序取同样多的数，只用其中决定寿命的那一个（`DrawBirths`）；每帧只减寿命（`AgeLives`）。要取几个的规格在上面那份文件里。
- **每个发射器自己定**（`ParticleEmitter::m_PlaceDraws`，读设置时定）：只有 Ballance 用到的四种，而且没有偏转器、没有相互作用器；其余照 `age`。加一种，就在 `DrawsToPlace` 里加一行：位置和方向一共取几个。
- **少读输入：** 只读决定个数和寿命的那几个。块被打开时看一次，有输入接着参数运算就照旧全读，因为运算可能自己取随机数。**块开着的时候再改图接上一个运算，要到下次打开才看得到。** Ballance 的脚本不这样做。
- **运行中改设置：** 加上或去掉偏转器、相互作用器，使发射器在这一档和 `age` 之间换了一边时，它从空的重新开始；`age` 里粒子还在。Ballance 的脚本也不这样做。
- **快照：** 发射器的对象照旧，粒子那块内存换成一串寿命；原来写格子数的地方写 −2 减格子数，格子数不同的状态照样拒绝。`age` 的状态和 `draws` 的互相拒绝。
- **状态在哪：** 开关在每个 `CKContext` 一个的 `ParticleManager` 里（`SetUnseen` 的第二个参数，载入之前设），其余在发射器里。没有全局变量。
- **改了哪些文件：** 只有粒子系统自己的 `GeneralParticleSystem.cpp`、`ParticleEmitter.cpp/.h`、`ParticleManager.cpp/.h`，和播放器的 `studio_host.cpp/.h`；仓库里另改了 `unwatched/unwatched_blocks.cpp/.h`、`unwatched/state_exceptions.txt`（发射器大了 8 字节，空隙换了位置）和 `tools/state_diff.py`。
- **比较状态：** `state_diff.py` 给每个发射器多比一项 `lives`，全部寿命排好序；两档都有，所以粒子没了仍然逐个比到。清单是 `state_exceptions.txt` 再加 `state_exceptions_draws.txt`。

### 0105 script-notifications：谁要改脚本，谁先说一声

编译好的代码执行时不核对假设，所以会打破假设的人要在**改动之前**说（[`docs/impl/script-goal.md`](../docs/impl/script-goal.md) 第 2 节）。这个补丁给 CK2 加上听的接口，和 CK2 里每个写者的那一句话。谁写什么、说哪一种，见 [`docs/impl/compiled-frame.md`](../docs/impl/compiled-frame.md) 第 5 节的表；听的是下面的 0108。

- **没有开关，默认没人听。** 指针是空的时候 CK2 的行为和原来一样，代价是每处写者一次空指针判断；量到的在 [`docs/measurements/script-notify.md`](../docs/measurements/script-notify.md)。
- **两个接口，都在新头文件 `CKScriptListener.h` 里：**
  - `CKScriptListener` 每个 `CKContext` 一个，用 `SetScriptListener` 交进去：`Edited`（图要变，附哪个对象；空表示什么都可能变）、`Relocated`（只有参数的缓冲区要搬家）、`Deleted`（对象正在析构，只有地址还能用）、`Read`（有人要读可能欠着的记账，全部脚本）、`Restored`（宿主要把状态整个盖掉；图不在内，恢复时图也要变的，照平常点名说）。
  - `CKScriptWatcher` 每个根脚本一个，用 `CKBehavior::SetScriptWatcher` 挂到它的每个行为上：`Moved`（脚本停在哪要被外面动，或者 CK 自己要跑它的一部分）、`Read`（只问这一个脚本）。不用全局计数，一个脚本动了不惊动别的。
- **一条消息管到发消息的那个函数返回为止，** 子类或外层的函数对同一个对象接着写的也算；有时说了却没有改成。听的人在下一批脚本运行之前再去看图，不在消息里看。
- **欠着的记账：** 编译好的帧可以先不写线的次数和标记、`CKBEHAVIOR_EXECUTEDLASTFRAME` 和 `CKBehaviorManager` 的那张表、`CKStats`。凡是把这些交出去的公开函数，先发 `Read`。每帧开头 `PreProcess` 清空那张表时**不说**，补丁也没有给出知道的办法：要用的人在自己放执行器的补丁里带一个钩子。
- **`CKObject::m_ObjectFlags` 不再公开**（用户 2026-12-22：“不再公开这个成员”）。读用 `GetObjectFlags`，写用 `ModifyObjectFlags`：端口或参数的位真的变了，就由它发消息。唯一不说话的写法是 `CKBehaviorIO::SetActive`，只给 CK 自己的解释器用，它开始执行时已经说过。
- **宿主那一半（`tas-studio/0004`）：** 存快照之前、数哪些初始状态块跑过之前发 `Read`，恢复之前发 `Restored`，对象标志改用上面两个函数读写。恢复会写到的东西里，属于图的只有几样：行为是哪一种、线的延迟初值、端口的方向、参数的种类位；都经 CK2 自己的写法，不同才说 `Edited`（行为标志用 `SetFlags`，延迟初值先比再写）。`--script-image` 的恢复（`hosts/image`）也一样。

**头文件改了什么**（照 SDK 编译的 mod 看得见）：

| 头文件 | 改动 |
|---|---|
| `CKObject.h` | `m_ObjectFlags` 变成私有，位置不变；`ModifyObjectFlags` 先看变了哪些位 |
| `CKBehaviorIO.h` | `SetType`、`Activate`、`SetOwner` 先说；新增 `ScriptMoved` 和受保护的 `SetActive` |
| `CKBehaviorLink.h` | `GetActivationDelay`、`SetActivationDelay`、`ResetActivationDelay`、`SetInitialActivationDelay` 先说；`GetFlags`、`SetFlags` 改用上面的函数；新增 `ScriptMoved`、`ScriptRead` |
| `CKParameterIn.h`、`CKParameterLocal.h` | `GetSharedSource`、`GetRealSource`、`GetDirectSource`、`IsEnabled`、`IsMyselfParameter` 改用 `GetObjectFlags`；`Enable` 改用 `ModifyObjectFlags` |
| `CKBehavior.h`、`CKContext.h` | 新增设置、取出听者的函数；各在**末尾**多一个指针，2002 年的 DLL 编死的偏移都不变 |

`CKObject`、端口、线和参数的大小不变；`CKBehavior`、`CKContext` 在 64 位下各大 8 字节，自己派生或分配它们的代码要重新编译。

**管不到的：** 已经照旧头文件编译好的代码。上面这些函数内联在它里面，直接写成员的也照样能写，都不会说话。积木块里缓存下来的可写指针不在此列：参数的值怎么写都不发消息，编译好的代码每次从原处读。

### 0108 lean-code：全部图跑精简码

- **开关：** 播放器的 `--lean`，批处理和交互模式（编辑器经管道驱动）都收。不给就是关，和以前一样由 CK2 的图解释器走图；给了，这个 `CKContext` 里每个根脚本、每次嵌套的执行都跑 reCK2 编出来的精简码，平常是优化过的图体，CK2 的图解释器一次也不走。结果逐字节相同。不能按脚本混用。
- **`--no-lean`** 明说不开。两个都不给，照构建的默认（现在是关）。
- **`--lean-check N`** 是测试用的：每 N 个机会（从外面来的每次执行开始时、每次块调用前后）把活的图重读一遍，和编译、链接时的比，不同就计数。规则见 [`lean-code.md`](../docs/spec/lean-code.md) §6。
- **用核函数时**（`--kernels`，或构建的默认），图体直接调核函数，不经 `CKBehavior::Execute`（[`lean-code.md`](../docs/spec/lean-code.md) §8.7）；`--lean --no-kernels`，块全部照常 `Execute`，图体编的时候就定了，执行时不问有没有核函数。
- **在标准错误里报**，批处理在放完一遍时（`--ss-gate` 这类之后再恢复、再放的不在内），交互模式在会话结束时（各次运行和恢复都在内；中途被杀掉就没有）：精简码和 CK2 的解释器各执行了几张图；块调用里几次按核函数、几次照常、其中几次是因为当时没有挂着链接；其中几次从头到尾在图体里，看了几次停在哪里，没有跑图体的各是什么原因；编了几份、在缓存里找到几份、花了多少；做了几个实例、什么时候做的、链接花了多少；编译连链接在内，关卡开始以前和开始以后（第一次“关卡开始”的消息为界）各做了几个、各花多少；收到几条通知。
- **编译不算在脚本的时间里。** 做一个实例（读图、编译、链接）花的时间由 `CKScriptProfile::Compiled` 从 `phase_ms` 和当时正在跑的脚本里减掉，另记在 `script_profile.json` 每一段的 `compilations`（几个）和 `compile_ms` 里。没开 `--lean` 时都是 0。
- **库怎么进引擎。** 编译器、缓存、执行器、驱动就是仓库里 `include/reck2/lean`、`src/lean` 的那一份，不改也不拷。`tas-studio/0011` 导出 `RECK2_COMMIT` 那个提交（见 0114），`tas-studio/0012` 把这个提交换成带着精简码宿主的；`ck2/0108` 在引擎的 CMake 里 `add_subdirectory` 它的 `hosts/lean`。改了库，先提交，再改 `RECK2_COMMIT`。
- **`hosts/lean/` 只有 CK 才有的几样**（[`lean-code.md`](../docs/spec/lean-code.md) §12）：从活的图读出 `Source`；`CKGraphAccess`，指令在 CK 对象上是什么；`CkDriver`，接在 CK2 上，听 `Edited`、`Deleted`、`Restored`、`Read`，给每个实例的行为放一个看守。别的宿主照 `hosts/lean/CMakeLists.txt` 开头写的接，载入任何东西之前做一个 `CkDriver`，再把 context 的听者收到的每句话都转给它。
- **0108 给 CK2 加了什么：**
  - 新头文件 `CKGraphExecutor.h`：`Execute` 接在 `CKBehavior::Execute` 执行图的那个分支，不在管理器的循环里，所以 Call Script 和重新进入的执行也归它。每个 `CKContext` 一个指针。块自己由 `CKBehavior::Execute` 执行，或由图体按核函数调用。
  - `struct CKGraphAccess`，`CKBehavior`、`CKBehaviorIO`、`CKBehaviorLink` 唯一新增的朋友，由执行的人定义。
  - 新头文件 `CKGraphSteps.h`：解释器里两边都要做的几段原样抽成内联函数：入延迟队列、走延迟队列、按优先级入栈、清栈、执行开头的登记、脚本停下时清场景里的标志。
  - `GetInterpretedGraphs`：CK2 的解释器执行过几张图。
  - `CKScriptProfile::Compiled`：执行图的人编译花了多少。
- **单步调试**（`ProcessDebugStart`）走的是 CK2 的图解释器，所以装着执行器时返回 `CKERR_INVALIDOPERATION`。没装时不变。
- **0108 顺手改的一处：** `CKGetObjectDeclarationFromGuid` 原来用 `[]` 查表，问一个没有登记的 GUID 会在表里留下一条空的，以后 `CKGetPrototypeFromGuid` 就去读空指针。现在只查不加，返回值不变。
- **一个 `CKContext` 只有一个听的位置**（0105 的 `SetScriptListener`），归播放器：它自己的听者把每句话先转给核函数的 `Links`，再转给精简码的驱动，所以 `--lean` 和 `--kernels` 可以一起开。整个播放器里谁听、按什么次序，见下面的“谁在听”。2002 年的物理可能改了脚本而不说，不能和它们一起开。每批脚本之前的那一下是 0114 给听者加的 `Prepare`，0108 没有自己的。
- **要 0118。** 图体记着脚本停在哪里，不分清“积木块写的是自己”，每次调用都会让它忘掉。
- **新脚本怎么让驱动知道：** 载入和复制都要设行为的类型，那里 0105 已经发 `Edited`，所以没有加新的通知。漏掉也不会错，只是编译落到它第一次执行的时候。
- **状态在哪：** 驱动、缓存和实例都属于一个 `CkDriver`，一个 `CKContext` 一个，没有全局量，两个 context 之间什么都不共用。
- **关着时的代价：** 每张图的执行多一次空指针判断和一次计数；在 285H 上整个脚本阶段多约 1% 到 2%，和噪声差不多大。
- 头文件里 `CKContext` 又在末尾多了 16 字节，自己派生或分配它的代码要重新编译；别的类大小不变。

量到的数和怎么证明的在 [`docs/measurements/script-step3b.md`](../docs/measurements/script-step3b.md)（通用精简码）、[`script-step4.md`](../docs/measurements/script-step4.md)（图体）和 [`script-step5.md`](../docs/measurements/script-step5.md)（图体直接调核函数）。

### 0110 script-notifications-arrays：数组变了形状，也先说一声

数组不在图里，但编译好的代码可能存着某一格的地址。所以增删、移动、对调、排序行，增删、移动列，改列的类型，换掉一格里的参数，清空和载入之前，都由 `CKDataArray` 发 `Edited`，附上那个数组。

- **谁该理它：** 只有存着格子地址的帧，而且重新链接就够，不必重编。读写积木块自己每次向数组要地址，不用理。
- **不说的：** 往格子里写数、文字、对象，和参数的值一样，每次从原处读；写文字会换掉字符缓冲区，所以只能存格子的地址，不能存里面的字符指针。格子里的参数自己换缓冲区，`0105` 已经说 `Relocated`；数组被删，已经说 `Deleted`。
- `0105` 的 `CKScriptListener.h` 里 `Edited` 的注释补了一句，写明附的是数组时该怎么办。
- 没有开关，没人听时每次调用多一次空指针判断。一共 16 处；量到的在 [`script-notify-census.md`](../docs/measurements/script-notify-census.md)。`Copy`、`DataDelete` 和析构都先经过 `Clear`，由它说；它返回以后这几个函数还接着拆列或装上新的，不再说第二次。`PostLoad` 给空着的参数格子补上参数，也不说，之前的 `Load` 说过。听的人都要等下一批脚本运行之前才去看，所以看到的已经是改完的 **[读]**。数组析构时先来 `Edited`，再来 `Deleted`。
- 这个补丁还把 `0008` 的源文件加进构建，所以两个要一起打。

### 0008 script-notify-stats：数每个根脚本收到几次通知

- **开关：** 播放器的 `--script-notify-stats`（只用于 `--batch`），写 `OUT/script_notify.json`。不给就没人听。它自己当那个听的人，站在以后执行器的位置上，只数，不改任何结果。
- **数什么：** 从第一帧输入起，每个根脚本执行几次；两次执行之间有谁对它说过哪种话；每句话出自 CK2 的哪个函数，当时正在调用哪个积木块。
- **谁说的分八种：** CK 的解释器自己、积木块写自己、同一脚本里别的块、别的脚本、消息管理器、物理、每帧激活脚本的那一遍、其余（宿主、删除对象）。前面几种看正在执行哪个行为，没有块在执行时看调用栈；同一条调用路径只在第一次见到时解析名字。**函数名只有 Windows 上有**（用 dbghelp，要有 `.pdb` 放在程序旁边）；没有名字就认不出一次执行从哪开始，也分不出是谁说的，所以开始前先找一遍要认的那几个函数，缺一个就报出名字、不开始。
- **“改过”“搬家”“删掉”算到谁头上：** 每个脚本用到的行为、端口、线、参数、运算和来源，和编译好的帧要依赖的一样；数组算给有参数指着它的脚本，比真的存着格子地址的多。
- **恢复数多了：** 它把 `Restored` 记成没点名的“改过”，也就是每个脚本都要重编重链接；驱动和 `Links` 现在不这样（[`lean-code.md`](../docs/spec/lean-code.md) §12）。中途有恢复的运行（`--ss-gate` 这类）不要拿它的“改过”数重编了几次。
- 慢：每句话都取一次调用栈，打开时要三四倍的时间，不能同时计时。

```sh
BallanceMMOSimTool --studio-host --batch --tas RAW --level N --root GAME --out RUNS/a --unwatched age --script-notify-stats
python hosts/tools/notify_census.py RUNS --script Gameplay_Ingame
```

数出来的和结论在 [`docs/measurements/script-notify-census.md`](../docs/measurements/script-notify-census.md)。

### 0113 block-link：块上挂一张地址表

给积木块的核函数用（[`docs/spec/block-table.md`](../docs/spec/block-table.md) 第 3 节）。只改两个头文件，要先打 0105。

- `CKBehavior` 末尾多一个指针，`SetBlockLink`、`GetBlockLink` 存取。CK2 自己不看它，也不释放它；空的时候和原来一样。`CKBehavior` 在 64 位下再大 8 字节，自己派生或分配它的代码要重新编译。
- `CKBehaviorIO` 多一个受保护的 `ActiveWord`，给出“开着”那一位所在的字。和 `SetActive` 一样，经它写不发消息，所以只给跑这个块的一方用。
- 谁挂的谁在接线变了、参数的缓冲区搬家之前摘掉，时机由 0105 的通知给。

用它的是 `0114`。没有 `0114` 时，播放器带着它验过：`ck2/0101`–`0107`、`0113` 和 `tas-studio/0001`–`0005` 一起打在干净的检出上，37 份参考在关、`age`、`none` 三种开法下都逐字节相同（2026-12-23；不含 `ck2/0110`、`tas-studio/0008`）。播放器里没有谁挂地址表，所以这只说明补丁自己不改变什么。连同 `ck2/0110`、`tas-studio/0008` 的全部补丁，在 Linux x64（关、`age`）和 macOS ARM64 上也跑过 37 份参考，和 Windows 的参考逐位相同。

### 0114 block-kernels：执行图的时候调核函数

有核函数的积木块（34 种，积木块自己的源码另编一遍），CK2 执行图时调核函数，不调块自己的函数。结果一样，只是读写参数不经 CK 的接口。规则在 [`docs/spec/block-table.md`](../docs/spec/block-table.md) 第 3 节，数和证明在 [`docs/measurements/script-kernels-ck.md`](../docs/measurements/script-kernels-ck.md)。

- **开关：** 播放器在 Windows 和 Linux 的 x64、不带画面的那种构建里**默认开**（2026-12-23 起；合计都更快，数在量数那一页），批处理和编辑器经管道驱动都是；`--no-kernels` 是每个块都跑自己的函数。带画面的、2002 年物理的（32 位）、macOS 和 ARM64 默认关，因为它们没有带着核函数和参考比过；哪种构建默认开，写在 `studio_host.cpp` 的 `kKernelsByDefault` 一处。明说 `--kernels` 时不能和 2002 年的物理、`--script-notify-stats` 一起用；没明说时遇到这两样就不用核函数，不报错。对照和计时的脚本要写明用哪一种，不要靠默认。
- **检查：** `--kernels-check N`（只用于 `--batch`）每 N 帧把每个块的地址表重算一遍来比，并数核函数答了几次；结束时把不一致的个数写到标准错误。用核函数的每一次都另写一行：挂了几个块，几次因为输入没有来源而不挂。
- **CK2 里改了什么：** `SetBlockLink` 多收一个核函数，放在块自己的函数旁边，`ExecuteFunction` 有它就调它；`GetFunction` 仍然说块自己的函数。0105 的听者多一个 `Prepare`，每帧选好要跑的脚本以后、执行之前叫一次。没人用时，每次块调用多读一个空指针。每个块多 8 字节，自己分配 `BehaviorBlockData` 的代码要重新编译。
- **谁来挂：** reCK2 的 `Links`，从 `RECK2_COMMIT` 编进引擎。它是 0105 的听者，由宿主把消息转给它。核函数按地址写参数，不发 0111 的 `Written`；脚本的连续块开着时（`--script-image`），`Links` 在每次调核函数之前替它对这张表里的每个参数说一声 `Written`，两样可以一起开。平时不说，也不多花时间。
- 要先打 0105、0110、0113。`tas-studio/0011` 改了构建，用不用核函数都要有 `third_party/reCK2`。
- **编过、对过的：** 无画面的 64 位引擎，Windows（MSVC）和 Linux x64（GCC）。带画面的、32 位 2002 年物理的两种和 macOS、ARM64 都还没有编过这两个补丁。

### 0111 script-image：参数的值谁写过，也说一声

脚本状态的连续块（设计见 [`docs/impl/script-image.md`](../docs/impl/script-image.md)）要知道每个存着的值被谁写过。0105 只管图、接线和停在哪，这个补丁补上值，叠在 0105 上面，没人听时每处多一次空指针判断；HS12 一局写 535 万次值，等价玩法脚本量到约多 1.8%，别的看不出。

- **`CKScriptListener` 多两条消息**，都有空的缺省实现，已有的听者不用改：`Written`（`SetValue`、`CopyValue`、`SetStringValue` 之前）、`Lent`（`GetWriteDataPtr` 把地址交出去）。对每个参数都说，不只对脚本里的。
- **三处改得更准**，对按根脚本听的人没有区别，都是同一个根：
  - `CKBehavior::Reset` 停用子行为时，对子行为自己说，不只对外层的图说；
  - `CKBehaviorLink::ScriptMoved` 也对装着这条线的图说：线的延迟和标记算图的；
  - `CheckIOsActivation` 替没跑过的行为关掉输出端口时先说。这一处 0105 漏了：Wait Message 的输出由消息管理器打开，下一帧才关。
- **别的：** `CKScriptImageAccess` 在四个类里是友元；`BallanceMMOServer/CMakeLists.txt` 多编四个文件、多一个包含目录。
- **宿主那一半（`tas-studio/0009`）：** 播放器的 `--script-image`，只用于 `--batch` 和源码版物理，不给就是关，什么都不建。可以和 `--kernels` 一起开，不能和 `--lean`、`--script-notify-stats` 一起开（下面的“谁在听”）。
  - `on`：快照里脚本那部分（行为、线、普通参数值）从连续块取、往连续块比着写回；其余照旧。开着和关着存的状态互相拒绝，`state_diff.py` 只会读关着的。
  - `check`：同 `on`，另外每个 tick 用播放器原来的代码把脚本状态从 CK 的对象全部重读一遍，和连续块比，第一处不同就停，报出对象和它的上级。
  - `time`：同 `on`，另外每个 tick 用两种办法各存、比、退一次，写到 `OUT/script_image.txt`。

### 谁在听：一个位置，播放器来分

`SetScriptListener` 一个 `CKContext` 只有一个位置，归宿主。播放器放进去的是它自己的一个听者（`tas-studio/0012`），把每句话按加进来的次序转给下面几位：

| 次序 | 谁 | 开关 | 为什么在这里 |
|---|---|---|---|
| 1 | 核函数的 `Links` | 按构建的默认（见 0114 的开关），`--no-kernels` 没有 | 块上的地址表先摘掉，别人才听到为什么 |
| 2 | 精简码的 `CkDriver` | `--lean` | 收到消息时摘实例，或把欠着的写清 |
| 2 | 脚本的连续块 `CKScriptImage` | `--script-image` | 只记下哪一项变了，两个 tick 之间才去读，所以排在最后 |

- `Written`、`Lent` 每写一次值就来一句，只转给连续块；别人不要。
- **`--script-image` 和 `--lean` 不能一起开**，播放器报一行就退出：连续块靠 CK2 的图解释器说谁跑过、参数什么时候写过，精简码自己写标志和端口，不说。以后要接起来，由驱动直接告诉它。
- **`--script-notify-stats` 不能和前面三个一起开：** 它自己占着那个位置，也占着每个行为的看守。
- `CKScriptImage` 不再自己占位置；别的宿主也要把听到的每句话转给它。

### 0118 own-answers：积木块对自己做的不算消息

0105 的看守（`CKScriptWatcher`）多一个字段 `Calling`：谁在执行这个脚本，谁就在调用一个块的前后写上、放回。`Calling` 是自己的时候，下面几处不说话：`ActivateInput`、`ActivateOutput`、端口的 `Activate`、只动 ACTIVE 或“等消息”的标志改动、`Execute` 的第一行和收掉 ACTIVE 的那一处、读自己的标志。别的照旧，`Reset` 自己也照旧说。

- 没有人写 `Calling` 时，除了下面两条，说话的地方只差一处：`Execute` 收掉 ACTIVE 之前多说一次。脚本的连续块和 `--script-notify-stats` 因此不受影响。装着图执行器（0108）时，图的 `Execute` 不说，由执行器自己决定。
- 0108 的 `WalkDelayedLinks` 直接写 ACTIVE，只在终点不是这张图自己的子行为时，或者看守不是同一个时才说。所以 CK2 自己的解释器走延迟队列时，对图自己和它的子行为也不说了；图的 `Execute` 开头已经对这个脚本说过。
- `CKBehaviorLink::GetActivationDelay` 改为对所有脚本说 `Read`，`SetActivationDelay`、`ResetActivationDelay` 改为发 `Edited`，都不再顺着链接的端口去找看守，`CKBehaviorLink::ScriptMoved` 因此拿掉了：积木块毁掉自己以后，CK2 还留着连在它上面的链接，端口已经不在了，原来那样会读到释放掉的内存（`ck_graphs` 的 `destroy-self`、`delay-of-a-destroyed-blocks-link`）。拷贝和存盘照旧顺着端口找，CK2 自己在那里也要读端口。这两个改倒数的函数引擎自己不调，只有宿主或积木块会，所以多摘一次实例不要紧。
- 新增 `CKBehavior::ScriptAnswered`（受保护）、`CKBehaviorIO::ScriptAnswered`；没有看守时每处仍是一次空指针判断。规则在 [`lean-code.md`](../docs/spec/lean-code.md) §8.4、§12。

## 比较完整状态：`tools/state_diff.py`

球轨迹和事件相同还不够：故意让粒子早一帧死，37 份参考的轨迹、事件、哈希仍然全部相同，只有完整状态看得出来。所以另比整个引擎的状态（播放器快照里的全部内容，按对象、按字段拆开）：

```sh
R="--studio-host --batch --tas RAW --level N --root GAME --snapshots 10000 --ss-cold 1"
BallanceMMOSimTool $R --out OUT/a --ss-export A
BallanceMMOSimTool $R --out OUT/b --ss-export B
BallanceMMOSimTool $R --out OUT/c --ss-export C --unwatched age
python hosts/tools/state_diff.py A C --again B --except hosts/unwatched/state_exceptions.txt
```

- 导出的目录要先建好。`--ss-export` 总会另写 `names.txt` 和 `first_picture.bin`，不导出时没有代价。`names.txt` 按状态记名字，因为重开或退出后编号会给别的对象用。A、B 是同一个引擎、同样参数的两次运行：它们之间就不同的地方（没写过的内存）不算数。
- 清单以外有任何一处不同就列出来，返回 1。清单每行写明字段、对象、理由；`draws` 再加上 `state_exceptions_draws.txt`；`skip` 拿 `age` 作参照，再加上 `state_exceptions_skip.txt`。播放器在游戏结束以后不再存状态，那以后只能靠下面的活动次序。
- 活动对象表另比两边都有的对象的先后次序，它就是脚本执行的次序。

`none` 不比完整状态，只比结果：

```sh
python hosts/tools/replay_diff.py REFERENCE NEW
```

隔一段时间存的状态看不到只跑了两帧的对象，所以每个 tick 的活动次序另外比：

```sh
BallanceMMOSimTool ... --out OUT/a --activity-log
BallanceMMOSimTool ... --out OUT/b --activity-log --unwatched age
python hosts/tools/activity_diff.py OUT/a OUT/b
# skip（REF 用 age）：--without '^All_Balls: o(n|ff) Ball_LightningSphere$'
```

参考 TAS 从不离开关卡，也几乎不掉球，脚本被停用、换新球时的行为要另放几份输入：`python hosts/tools/menu_input.py IN.raw OUT.raw restart|quit|fall`，然后照上面比状态和活动次序。`skip` 要查的掉球用 SR02、`--frames 6000`，那时 All_Balls 排到了 All_Sound 前面。默认只放开头 1500 帧；要看的块在这之前得已经跑过，否则用 `--frames` 放长或者换一关。退出会改写游戏目录里的 `Database.tdb`，用一份拷贝。
