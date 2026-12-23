# 宿主补丁

把 reCK2 装进现成的 CK2、以及用它的宿主，所需要的改动。计划见 [`docs/impl/script-goal.md`](../docs/impl/script-goal.md)。这里只有补丁和小工具；引擎的源码、游戏文件和参考 TAS 都不在仓库里。

| 目录 | 是什么 | 打在哪 |
|---|---|---|
| `ck2/` | 对 CK2（和少数积木块）的补丁，路径从 BallanceMMO 的根目录算起 | BallanceMMO `275831ae`（Ballanced `899db89`、CK2 `a821135`、CKBuildingBlocks `15ffead`），连同 BallanceTASStudio 自己的补丁 |
| `tas-studio/` | 对无头 TAS 播放器的补丁（`engine/host`） | BallanceTASStudio `6cca9be`（v1.12.2） |
| `unwatched/` | 没人看、没人听时换进去的空块、不执行的脚本（源文件，和引擎一起编译），以及它们允许改动的状态清单 | 拷进 `engine/host/` |
| `tools/` | 读量出来的结果，比较完整状态 | — |

`ck2/0101` 和 `tas-studio/0001`、`ck2/0103` 和 `tas-studio/0002`、`ck2/0105` 和 `tas-studio/0004`、`ck2/0107` 和 `tas-studio/0005`、`ck2/0112` 和 `tas-studio/0010` 各是一对，要一起用。`tas-studio/0003` 只给对照用：导出状态时写对象名，记下每个 tick 谁在跑。播放器补丁按编号打。

全部补丁（`ck2/0101`–`0107`、`tas-studio/0001`–`0005`）一起打在一份干净的检出上验过一次（2026-12-22）：都能打上，编得出来，37 份参考在关、`age`、`none`、`age` 加空的和满的凸包目录、`age` 加逐脚本计时这六种开法下，都和没打补丁的引擎逐字节相同。`ck2/0112` 和 `tas-studio/0010` 是最后加的，对着 `ck2/0101`–`0110`、`0113` 和 `tas-studio/0001`–`0008` 生成，要和它们一起打；这样在干净检出上编过、对过（关、`age`、`draws`、`none`、`skip`），见 [`script-strip.md`](../docs/measurements/script-strip.md)。

## 构建

在 BallanceTASStudio `6cca9be` 的一份自己的检出里（带 `third_party/BallanceMMO` 和它的子模块、`third_party/SDL`）：

```sh
cp RECK2/hosts/ck2/*.diff engine/patches/common/          # 编号从 0101 起，排在它自己的补丁后面
git apply RECK2/hosts/tas-studio/*.diff
cp RECK2/hosts/unwatched/*.h RECK2/hosts/unwatched/*.cpp engine/host/
python engine/build/build_engine.py --flavour x64soft --out OUT
```

播放器补丁一层叠一层，直接用上面的命令打；`git apply --check` 单独查 0001 以后的某一个，或者几个一起查，都会报错，不说明补丁坏了。环境变量见那个脚本开头的说明。它把固定的源码导出到 `OUT/src`，依次打补丁，编出 `BallanceMMOSimTool`（64 位，x87 软件模拟，RelWithDebInfo）。

对照：`engine/tools/gate_host.py` 放全部参考 TAS；和没打补丁的引擎比时，`trace.bin`、`events.bin`、`level.bin`、`trace.txt` 逐字节相同，`done.json` 除了三个计时字段相同。

退出关卡再进一关的输入（第一关之后进第 1、2、5、6 关，各一份）也对过：打了补丁的引擎在 `--unwatched` 关、`age`、`none` 下都不崩溃，输出和没打补丁的逐字节相同。第二关里按键对不上，球反复掉下去直到游戏结束，没有过小节，也没有过关，所以这只说明再进一关和之后的几次重生没问题，不等于完整打过第二关。

播放器补丁原来打在 `12d05b1`（v1.12.1）上。v1.12.2 修了一个错：同一次运行里退出关卡再进一关，播放器还按旧的 CK 编号认地面、钢轨的组和推力块，碰到第二关的东西时可能崩溃，或者把接触的种类认错。引擎部分只改了 `studio_host.cpp`，引擎的固定版本和它自己的补丁都没动。补丁搬过来只变了行号，内容没变。没打补丁的新旧两个引擎在 37 份参考上逐字节相同，所以没有重新计时。

## 有人看、没人看：几档

宿主自己选，默认是第一档。后面几档只给没有画面、没有声音的宿主；选了就不能改回来，快照只在同一档之间存、退。

| 档 | 留着什么 | 拿掉什么 | 谁能用 |
|---|---|---|---|
| 关（不给 `--unwatched`） | 全部 | 什么都不拿，和没打补丁的引擎逐字节相同 | 真实游戏、看画面的宿主，以及任何宿主 |
| `age`（0103） | 每个脚本照跑；粒子的随机数、出生、寿命 | 只画画、只出声的积木块；粒子的位置、颜色、大小 | 没人看、没人听的宿主。公用随机数和原版一致，`--tas-orig-random` 也能用 |
| `draws`（0109） | 同 `age`，但每个粒子只留剩下的寿命 | `age` 拿掉的，加上粒子本身 | 同 `age` |
| `skip`（0112） | 同 `age`，另外两个脚本除外 | `age` 拿掉的，加上：Sound_Manager 和 P_Extra_Life Anim Script 整个不执行，每帧不再找鼠标下面是什么 | 同上，而且宿主自己也不读这两个脚本写的东西（声音在不在放、加命球的影子显不显示），也不看 Ball_LightningSphere 活动到什么时候，没有鼠标 |
| `none`（0103） | 每个脚本照跑 | `age` 拿掉的，加上粒子和它们的随机数 | 没人看、没人听，而且玩法不和粒子共用随机数的宿主；不能和 `--tas-orig-random` 一起用 |

`skip` 是 `age` 往前一步，不是 `none` 往前一步。C++ 接口是两个函数（`unwatched::install`、`unwatched::skip`），宿主可以拿别的粒子做法配 `skip`，但只试过 `age` 加 `skip`；播放器也只给这一种。

## 补丁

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
python hosts/tools/compare_scripts.py RUNS x --rows 30      # 实际和统一口径两个数，和 ballance-tas 自己的逐脚本输出并排
```

哪个脚本算进哪一类只写在 [`tools/script_groups.py`](tools/script_groups.py) 一张表里，每行带理由；表里没有的列为 `not classified`，不算进统一口径。

### 0102 clock-only-when-profiling：只在量的时候读时钟

原来每个行为、每个参数运算每执行一次都读两次时钟，没人看也读。改成只有打开 CK2 自己的 profiling（`CKContext::EnableProfiling`）时才读。没有另外的开关，**打上就一直生效**，和 `--unwatched` 无关。

改的只有这些时间值本身：不开 profiling 时，各行为的 `m_ProcessingTime` 和物理的两个计时停在 0。游戏里读得到它们的只有 Exit Level 里的 Get Profiler Values（输出 HasPhysicsTime、DePhysicalizeTime）；两个输出各写进一个局部参数，没有任何输入读它们。它们是墙上时间，原版每次运行也不同。37 份参考的输出逐字节不变。

### 0103 unwatched：没人看、没人听

- **开关：** 播放器的 `--unwatched age` 或 `--unwatched none`（只用于 `--batch`）。不给就是关，一个积木块也不换，参考 TAS 的输出和没打补丁的引擎逐字节相同。
- **做法：** 脚本一个不少地照跑，只把“只画画、只出声”的积木块换成什么都不做的替身：端口、输出、在哪一帧输出、在哪一帧结束都照旧。没有目标或对象时也一样，只是不返回原来的错误码；CK2 只看返回值里“下一帧还要不要跑”那一位。用 CK 自己的 `CKBehavior::SetFunction` 换，不改 CK2；在一个管理器的 `PostLoad` 里做，那时所有积木块的载入回调都跑完了，以后再载入的文件也会经过这里，拷贝出来的积木块带着替身。
- **一张表：** [`unwatched/unwatched_blocks.cpp`](unwatched/unwatched_blocks.cpp) 的 `kTable`，每个积木块一行；玩法也用到的块写明只在哪几个脚本里换。端口行为和 Virtools 自己的 `Nop` 一样的，直接用 `Nop` 注册的函数；其余三个替身：
  - `nop_on_target`：没有目标时照原版什么都不做、输入也留着，有目标时同 `Nop`。
  - `work_when_triggered`：有输入的那一帧交给原来的函数（输出、第一次要建的对象都在那一帧），中间的帧只表示“还在跑”。原版会自己停下的情形（没有目标、对象没了、脚本停用后天空的实体没了）也交给原来的函数。天空的实体从 BallanceTASStudio 补丁 `0009` 的 `BtsSkyGet` 查。
  - `no_particles`：粒子块开着就一直开着，一关就结束，没有粒子。
- **粒子两档：**
  - `age`：粒子块照跑，取随机数、出生、寿命、结束的那一帧都和原版一样，只是粒子不动、不变色（`ParticleManager::SetUnseen`）。
  - `none`：一颗粒子也没有，不取随机数。**TAS 宿主用这一档**：三个爆炸脚本的随机数是宿主自己的，球不受影响。加了 `--tas-orig-random` 时它们和粒子共用随机数，播放器拒绝 `none`，用 `age`。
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

- **开关：** 播放器的 `--unwatched skip`，或者宿主自己在装完 0103 之后调 `unwatched::skip(context)`。不调就什么都不变。
- **不执行的脚本：** [`unwatched/unwatched_blocks.cpp`](unwatched/unwatched_blocks.cpp) 的 `kSkipped`，现在两个：**Sound_Manager**（滚动声、碰撞声、各种音效）和 **P_Extra_Life Anim Script**（加命球上下浮动、发光、影子）。进这张表要同时满足：它写的东西没有表外的脚本读，除非读的那个脚本自己的输出哪里也不去；不取公用随机数；不发消息、不启动别的脚本；不建也不删对象。逐个脚本的检查在 [`docs/measurements/script-strip.md`](../docs/measurements/script-strip.md)。
- **做法：** 文件载入后给这两个脚本做记号（行为标志里的一位 `CKBEHAVIOR_SKIPPED`，拷贝会带着，存进文件、从文件载入时去掉），CK2 的 `CKBeObject::ExecuteBehaviors` 碰到有记号的就跳过，每个活动脚本多看一位。脚本照样被激活、停用、重置，留在它原来的各个列表里；主人也照样留在活动对象表里、位置不变，别的脚本的执行次序才不变。
- **和 `age` 比，CK 的对象里不同的：** 全部列在 [`unwatched/state_exceptions_skip.txt`](unwatched/state_exceptions_skip.txt)：
  - 两个脚本自己的积木块、连线、参数停在载入时的样子。Sound_Manager 不再等消息，也不在球和木板上挂碰撞监听。
  - 它播的声音在不在放、放到哪：滚动声，和过小节、变球、掉落、加命等音效。
  - 加命球影子的显示标志，和渲染器里的显示次序。
  - Ball_LightningSphere 活动得更久：它等 Misc_Lightning 放完，`skip` 里没有人去停这个声音。多出来的时间它只是每帧再问一句，没有东西读它。
- **鼠标：** `CKFontManager` 每帧在全部 2D 对象里找鼠标下面的那个，结果只有 Push Button 和 Drag'n'Drop 两种积木块读，游戏里一个也没有。`SetNoMouse` 之后不找，答案总是“没有”。自己做的关卡要是用了这两种块，就别用这一档。
- **快照：** 同 0103，别的档存的状态会被拒绝。

### 0104 extra-rotation-memo：加分球记住上一次的旋转矩阵

TT Extra 没被碰到时，每帧为 6 个小球各算一次旋转矩阵，用软件模拟的 `fsin`、`fcos`；帧长不变，矩阵就不变。现在每个小球记住上一次的矩阵，输入一样就直接用。没有开关，**打上就一直生效**；`--no-extra-x87` 走的是另一条路，用不到它。

- **按什么找：** 算矩阵用到的全部输入，按位比：角度、轴的三个数、x87 的精度和舍入方式。这是读本来就要用的输入，不是核对一条假设。不用 float 的 `==`。
- **记在哪：** 小球的链表节点里，每个积木块自己一串，没有全局变量，不同的 `CKContext` 之间不共用。
- **存、退、拷贝为什么弄不错它：** 输入和矩阵总是一起写，全部输入按位对得上才用，而矩阵只由这些输入决定；所以不管节点是留下的、拷贝来的还是退回以前记的，用到的矩阵都是对的。它不是状态：快照只读写节点原有的四个字段（`TTExtraListGet` / `TTExtraListSet`，没有改），不存它，新建的节点是空的。拷贝积木块时，通常 CK 随后发 `ATTACH`，块重新建链表；对错不靠这一点。
- 位置每帧都变，所以旋转本身、拉回半径 2、测距照算。

量到的数和怎么证明的在 [`docs/measurements/script-step1b.md`](../docs/measurements/script-step1b.md)。编译器的通用规则以后拿没改过的块做题：不打这一个补丁就是；0106 叠在它上面，要一起拿掉。

### 0106 x87-kernels：两个积木块的 x87 算术用真的 x87 指令

TT Set Dynamic Position 和 TT Extra 照原版的 x87 逐位算，原来全靠软件模拟。64 位 MSVC 不产生 x87 指令，所以给五个公式各写一个 MASM 小函数，结果逐位相同。默认开，运行时没有开关，**打上就一直生效**。它改的是 0104 之后的 `Extra.cpp`，要先打 0104。

- **五个公式：** 跟随（Set Dynamic Position 的三个坐标）；加分球没被碰到时的旋转和拉回半径 2；被碰到以后的飞开、追球；测距（决定有没有碰到，追球时每步都问）。
- **文件：** `BuildingBlocks/X87Kernels/x87_kernels.h` 里每个公式有软件模拟的写法（从两个块里搬来，运算和次序不变，是标准答案，也是别的平台用的代码）和块要调用的函数；`x87_kernels.asm` 是同样次序的指令。加一个公式就加一对，没有通用的汇编层。
- **什么时候用指令：** 线程的 x87 设置是 64 位或 24 位、就近舍入（控制字 037Fh、007Fh）。别的精度和舍入走软件模拟。设置每次都读，进去时换上控制字，出来时放回原来的。
- **NaN 也逐位相同：** 每个浮点数先用 `FLD` 读进来再算，不直接当运算的内存操作数。两个 NaN 相遇时硬件要挑一个，先读进来，发信号的 NaN 已经变成安静的，挑法就和软件模拟一样。
- **没有 x64 MASM 的地方：** `cmake/BallancedHeadless.cmake` 在配置时决定：编译器是 MSVC、目标是 x64、找得到 `ml64`，才编 `.asm` 并定义 `X87_KERNELS`；否则只编软件模拟，结果相同。`-DBMMO_X87_KERNELS=OFF` 强制只用软件模拟。用了哪一种，配置时打印一行。
- `--no-extra-x87` 走的仍是 TT Extra 普通浮点的那条路，和这里无关；Set Dynamic Position 不受它管。

量到的数和怎么证明的在 [`docs/measurements/script-x87-kernels.md`](../docs/measurements/script-x87-kernels.md)。

### 0107 hull-cache：凸包算一次，存在盘上

- **开关：** 播放器的 `--hull-store DIR`（批处理试过；TAS Studio 连着用走同一段代码，没有单独试；目录没有就建）。不给就和以前一样，什么都不读不写。2002 年的物理 DLL 自己算凸包，两个一起给会被拒绝。
- **存什么：** 物理给网格算出来的每一块碰撞面一个文件，凸的、凹的都存，菜单里就建好的那些也存。只有用几个球拼出来的碰撞面不存，它没有网格，参考里也没有。一关 114 到 141 个文件，2.0 到 9.9 MB；十三关合起来 632 个文件，42.8 MB。
- **怎么找：** 文件名是全部输入的哈希，**打开以后再把全部输入逐字节比一遍**：格式版本、引擎构建号、缩放、当时的 x87 精度和舍入、每个网格的顶点位置，凹的网格再加面。只和构建号不同的引擎同用一个目录没有关系，各存各的；换了引擎版本，第一次载入重算。构建号由固定的源码、补丁和构建配方算出；**换了编译器，或者直接改了导出的源码再增量编译，构建号不变**，这时要换一个空目录。
- **不用它的时候：** 文件缺了、断了、多了一个字节、坏了、是别的输入的，都当作没有，现算一遍，再用好的换掉它。校验和从输入接着算到碰撞面，所以别的凸包接在对的输入后面也认得出；连校验和一起伪造的认不出，这只是本机的缓存，不防这个。写不进去也只是下次再算。
- **几个引擎同用一个目录：** 先写在旁边，写完再改名，读的人看不到半个文件；两边同时写同一个，内容相同，谁先谁后都行；别人正开着那个文件时改名会失败，不计入“存了几个”，所以取的加存的可以比凸包总数少。引擎中途被杀会留下一个 `.part`，没有人读它。没有引擎在跑时可以随时把目录清空；旧版本引擎的文件不会自己消失。
- **x87 精度：** 原版第一次算凸包会把线程的精度提到 64 位，以后不降。从盘上取到时在同一处照样提，和进程内的记忆一样。
- **和进程内的记忆（BallanceMMO 的引擎改动 #24）：** 键是同一个（多了网格的个数和面），放回去的办法也一样。凸的先问记忆，再问盘，再算；凹的不进记忆，和以前一样。
- **状态在哪：** 目录和三个计数在宿主的一个 `PhysicsHullStore` 里，物理管理器只拿着指针；没有全局变量。运行结束时在标准错误里报取了几个、存了几个、几个不能用。

量到的数和怎么证明的在 [`docs/measurements/script-step9.md`](../docs/measurements/script-step9.md)。

### 0105 script-notifications：谁要改脚本，谁先说一声

编译好的代码执行时不核对假设，所以会打破假设的人要在**改动之前**说（[`docs/impl/script-goal.md`](../docs/impl/script-goal.md) 第 2 节）。这个补丁给 CK2 加上听的接口，和 CK2 里每个写者的那一句话。谁写什么、说哪一种，见 [`docs/impl/compiled-frame.md`](../docs/impl/compiled-frame.md) 第 5 节的表；现在还没有产品代码在听。

- **没有开关，默认没人听。** 指针是空的时候 CK2 的行为和原来一样，代价是每处写者一次空指针判断；量到的在 [`docs/measurements/script-notify.md`](../docs/measurements/script-notify.md)。
- **两个接口，都在新头文件 `CKScriptListener.h` 里：**
  - `CKScriptListener` 每个 `CKContext` 一个，用 `SetScriptListener` 交进去：`Edited`（图要变，附哪个对象；空表示什么都可能变）、`Relocated`（只有参数的缓冲区要搬家）、`Deleted`（对象正在析构，只有地址还能用）、`Read`（有人要读可能欠着的记账，全部脚本）、`Restored`（宿主要把状态整个盖掉）。
  - `CKScriptWatcher` 每个根脚本一个，用 `CKBehavior::SetScriptWatcher` 挂到它的每个行为上：`Moved`（脚本停在哪要被外面动，或者 CK 自己要跑它的一部分）、`Read`（只问这一个脚本）。不用全局计数，一个脚本动了不惊动别的。
- **一条消息管到发消息的那个函数返回为止，** 子类或外层的函数对同一个对象接着写的也算；有时说了却没有改成。听的人在下一批脚本运行之前再去看图，不在消息里看。
- **欠着的记账：** 编译好的帧可以先不写线的次数和标记、`CKBEHAVIOR_EXECUTEDLASTFRAME` 和 `CKBehaviorManager` 的那张表、`CKStats`。凡是把这些交出去的公开函数，先发 `Read`。每帧开头 `PreProcess` 清空那张表时**不说**，补丁也没有给出知道的办法：要用的人在自己放执行器的补丁里带一个钩子。
- **`CKObject::m_ObjectFlags` 不再公开**（用户 2026-12-22：“不再公开这个成员”）。读用 `GetObjectFlags`，写用 `ModifyObjectFlags`：端口或参数的位真的变了，就由它发消息。唯一不说话的写法是 `CKBehaviorIO::SetActive`，只给 CK 自己的解释器用，它开始执行时已经说过。
- **宿主那一半（`tas-studio/0004`）：** 存快照之前、数哪些初始状态块跑过之前发 `Read`，恢复之前发 `Restored`，对象标志改用上面两个函数读写。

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
- 清单以外有任何一处不同就列出来，返回 1。清单每行写明字段、对象、理由；`none` 再加上 `state_exceptions_no_particles.txt`；`skip` 拿 `age` 作参照，再加上 `state_exceptions_skip.txt`。播放器在游戏结束以后不再存状态，那以后只能靠下面的活动次序。
- 活动对象表另比两边都有的对象的先后次序，它就是脚本执行的次序。

隔一段时间存的状态看不到只跑了两帧的对象，所以每个 tick 的活动次序另外比；`none` 要把粒子对象除外：

```sh
BallanceMMOSimTool ... --out OUT/a --activity-log
BallanceMMOSimTool ... --out OUT/b --activity-log --unwatched age
python hosts/tools/activity_diff.py OUT/a OUT/b
# skip（REF 用 age）：--without '^All_Balls: o(n|ff) Ball_LightningSphere$'
# none：--without '^(P_Extra_Point_(Ball_Hit)?Frame\d+|P_Extra_Life_Particle_\w+|Ball_Particle_Frame|P[CS]_\w+Flames_\w*Flame)'
```

参考 TAS 从不离开关卡，也几乎不掉球，脚本被停用、换新球时的行为要另放几份输入：`python hosts/tools/menu_input.py IN.raw OUT.raw restart|quit|fall`，然后照上面比状态和活动次序。`skip` 要查的掉球用 SR02、`--frames 6000`，那时 All_Balls 排到了 All_Sound 前面。默认只放开头 1500 帧；要看的块在这之前得已经跑过，否则用 `--frames` 放长或者换一关。退出会改写游戏目录里的 `Database.tdb`，用一份拷贝。
