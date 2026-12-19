# CK 脚本引擎设计（草稿，2026-12-17 / 18）

> 状态：设计草稿，未写产品代码，未提交。
> 引用的 BallanceMMO 代码都是 `collision-overhaul @ 617afd17`（主检出 `D:/repos/BallanceMMO`）；本 worktree 从 `main` 切出，没有这些文件。
> 依据：L1–L13 原型普查（`.local-tools/work/SENG/census/`）、CK 调度调研（会话笔记 `ck-scheduling.md`）、BallanceMMO 补丁清单（会话笔记 `script-walks-inventory.md`）、SDIAG 普查（`.local-tools/work/SDIAG/`）。

## 0. 为什么做，做成什么

### 0.1 起因

2026-12-17 的普查：L6 公测录像，13 人，K=20，前 8000 tick，E 核。

- 每个客户端每 tick 约 **1.8 ms** 花在脚本状态上：
  - 完整抓取一次 1.16 ms，每 tick 1.2 次；
  - 恢复一次 1.27 ms，每 3 tick 一次。
- 其中约 **0.86 ms** 是数据根本没变却每次重做的：22 个安静脚本的复制 100% 逐字节相同，加上恢复时的检查和物理尾写回。
- 真正活跃的只有风扇 1 个 + 8 个风扇粒子脚本：
  - 风扇只有约 5% 的字段变过；
  - 7 个粒子脚本整局没变过。
- 锚点上完整遍历一遍全部脚本约 3.5–4 ms，所以不需要持久化。

BallanceMMO 现在用七层**运行时**缓存，再加两个小缓存，把这笔账压下来（§C.3）。每一层都是边跑边学“这个脚本好像没变”，再靠 verify 兜底。另外还有约 20 处手写的图遍历和图补丁，以及 14 处宿主写入（§C.2）。

### 0.2 用户的两次决定

**2026-12-17，加载时 / 运行时：** 脚本状态的工作要分成“加载时”和“运行时”两半，尽量挪到加载时。
- 做一套类似编译器的东西，从 IR 里拿到全部初始状态和所有可能的变化。
- 只要给定相同输入、输出逐位相同，编译后的代码可以代替 CK 执行。

**2026-12-17，改范围：** 这套东西**独立于 BallanceMMO**。
- 它直接负责处理、编译、运行 CK 脚本。
- BallanceMMO 之后来接入它。
- BallanceMMO 那边的大量脚本补丁要清理掉。

### 0.3 本文的三部分

```mermaid
flowchart LR
  subgraph A["甲：CK 脚本引擎（独立，和游戏无关）"]
    FE["前端：从 CK 读图"] --> IR["IR"]
    SUM["BB 行为摘要表"] --> AN["分析"]
    IR --> AN --> LAY["状态布局 + 改动标记"]
    AN --> LOW["降级成执行计划"] --> EXE["执行器 / 代理 BB"]
    LAY --> SNAP["快照 / 恢复 / verify"]
    EXE --> SNAP
  end
  subgraph B["乙：宿主契约"]
    PORTS["端口：物理、外部写入、日志"]
    XF["变换声明"]
    API["快照 / 恢复 / 读状态 API"]
  end
  subgraph C["丙：BallanceMMO"]
    RULES["Ballance 规则表（薄）"]
    RB["回滚 / 会话 / 线协议 / 日志"]
  end
  RULES --> XF --> AN
  RB --> API --> SNAP
  PORTS --- EXE
```

**硬规矩：** 甲里不出现任何 Ballance / BallanceMMO 的名字。
- 不出现 `P_Modul_18`、`IngameParameter`、区段、会话、`note_script_write`。
- Ballance 特有的知识（哪些脚本参与回滚、哪些图要改接线）全放进丙的规则表，经乙的接口告诉引擎。

**目标：**
1. 加载时：把全部脚本图读成 IR；算出每个状态字段是常量还是会变，以及会被谁改。
2. 运行时：
   - 快照只碰会变、而且确实被改动标记标过的字段；
   - 恢复只写不同的字段；
   - 运行时只剩一个观察：CK 执行的根脚本这一帧有没有被调度（它的标志位）。改哪些字段、连带影响哪些脚本，都由加载时的分析给出，不再边跑边学。
3. 可选：脚本由编译后的执行计划代替 CK 执行；状态在引擎的结构体里，快照就是拷贝结构体。
4. 每一步都能和 CK 逐 tick 对比完整状态（verify）。

**非目标：**
- 不改任何关卡逻辑；
- 不在引擎里做回滚、联网、日志格式；
- 不做 JIT；
- 不做跨进程持久化（§0.1：锚点全遍历只要几毫秒）。

---

## 甲、引擎

### A.1 前端：从 CK 读图

**只用公开的 CK API。** 这样零售端（原版 `CK2.dll` + 原版 BB DLL，在 Player.exe 里）和无头端（Ballanced 重写的 CK）跑同一份代码。现有的 `script_replay.hpp` 就是这么做的，也已经踩过坑：
- 写参数必须走 `GetWriteDataPtr`，不能 `SetValue`（会经 `DataChanged` 传播，见记忆 script-restore-parameter-propagation）；
- 零售 SDK 里 IO 对象的 `Activate` / `IsActive` 是内联、不导出的，要走 `CKBehavior` 自己的访问函数。

不写 `.nmo` 文件解析器：
- 运行时用不上；
- 离线工具（普查、文档）可以用无头 Ballanced 加载关卡后再读。

**两个读的时刻：**

```mermaid
sequenceDiagram
  participant H as 宿主
  participant E as 引擎
  participant CK as CK
  H->>CK: 加载关卡文件
  H->>E: on_level_loaded()（第一个行为帧之前）
  E->>CK: 读全部脚本图和参数值
  Note over E: 文件初值 = 关卡文件里的值
  H->>CK: 宿主自己的锚点前准备（摆放、复制等）
  H->>E: build(规则表)（宿主的锚点）
  E->>CK: 再读一遍（拿锚点值），应用变换
  Note over E: IR + 分析 + 布局 + 执行计划
```

- **文件初值**：关卡文件刚加载完、任何脚本还没跑时读到的值。
  - 今天的 `sequencer_state` / `proximity_countdown_state`（`game/script_state.hpp`）就是这个思路的两个特例：在加载时记下 Sequencer 计数和接近块倒计时，锚点写回。
  - 引擎把它推广成“任何状态字段的文件初值都可查、可按规则写回”。
  - 零售端的限制：mod 只能从地图加载钩子之后的帧开始记，那之前如果有脚本已经跑过，记下的就不是严格的文件值。今天的接近倒计时已经单独报出这种“没记到”的块（`script_state.hpp` 的 unrecorded）。引擎沿用这个做法，记不到就报出来，不猜。
- **锚点值**：建 IR 时的当前值。
  - 零售客户端在锚点前可能已经玩了一段，所以锚点值和文件初值可以不同；
  - 这正是 Sequencer 那个 bug 的来源（设计 9.26）。
- **`CKStateChunk`**：已查过，运行时模式只写子块和图局部参数，缺激活状态、BB 局部参数、输出、延迟链接，不能当快照，也不能当初值来源。
  - 它只用于材质这类非脚本对象（`material_initial_state.hpp`、`trafo_sets.hpp`），不进引擎。

### A.2 IR

一个关卡（一个 CK 场景）一份 IR，挂在**引擎实例**上（一个 CK context 一个实例，没有全局可变状态）。

#### A.2.1 身份：路径键，不用 CK_ID

两个进程的 CK_ID 不同：SimTool 和客户端的启动路径不同，零售和无头也不同。IR 节点用**路径键**：

```
根脚本键 = 宿主对象名 # 同名序号 / 脚本在宿主上的下标 / 脚本名
块键     = 根脚本键 / 子块下标 / 子块下标 / …
参数键   = 块键 : {pin|pout|local} 下标     （参数运算：块键 : op 下标 : {in1|in2|out}）
```

- 用子块**下标**，不用名字：一张图里同名块很多（风扇里就有三个 `Deactivate Script`）。
- 同名宿主对象按加载顺序编号，再报出重名（BallanceMMO 的 CMF 一步就是被重名坑的，见 `unique_part_names.hpp`）。
- 运行时每个节点另存本进程的指针或 CK_ID，只在本进程用。

#### A.2.2 节点和边

以风扇 `P_Modul_18_MF Script` 的一角为例（`SDIAG/fan_describe.txt`）：

```mermaid
flowchart LR
  START(("Start")) --> GC["Get Cell<br/>[Get Cell]"]
  GC -- "Found" --> BS["Binary Switch"]
  BS -- "True" --> PX["TT Scaleable Proximity"]
  BS -- "False" --> DS1["Deactivate Script"]
  PX -- "In Range" --> AS["Activate Script<br/>Reset=1"]
  PX -- "In Range" --> PS["PlaySound"]
  AS -- "Out" --> PF["Physics Force（子图）"]
  PX -- "Out Range" --> DS2["Deactivate Script"]
  DS2 --> PF
  AS -. "跨脚本：激活 45269" .-> OTHER[["另一个根脚本"]]
  ARR[("数组格子<br/>P_Modul18_ActiveSounds")] -. 读 .-> GC
```

| IR 元素 | 内容 | CK 来源 |
|---|---|---|
| 脚本（根图） | 宿主对象、优先级、激活字、是否启动时激活 | `CKBeObject::GetScript`、`CKBehavior` 标志 |
| 图（子图） | 子块、链接、图自己的 pin/pout/局部参数、参数运算 | `GetSubBehavior*`、`GetSubBehaviorLink*`、`GetParameterOperation*` |
| 块（函数 BB） | 原型 GUID + 版本、IO 个数、参数、标志 | `GetPrototypeGuid`、`GetVersion` |
| 行为链接 | 出口 IO → 入口 IO，初始延迟 | `CKBehaviorLink`；计数按所属图的执行次数递减，不按帧（A.5.3） |
| 参数来源 | 每个 pin 的来源种类：pout / 局部 / 共享输入 / 参数运算输出 / `this` / 无 | `CKParameterIn::GetDirectSource / GetSharedSource / GetRealSource` |
| 参数去向 | 每个 pout 的去向：写它时 CK 会把值拷进去 | `CKParameterOut::GetDestination` |
| 参数运算 | 运算 GUID、两个输入、一个输出；**被读时才求值** | `CKParameterOperation` |
| 跨脚本控制边 | 激活/停用/重置哪个脚本 | 由摘要表（A.3）从块的 pin 常量里解出 |
| 消息边 | 发送（类型、目标）→ 等待（类型） | 同上 |

#### A.2.3 全局内存

脚本之间、脚本和宿主之间不经参数链接的通道，统称**全局内存**。IR 给每种一个“地址空间”，块的读写由摘要表落到具体地址上（常量传播能解出行列时精确到格子，解不出就是整列或整个数组）：

```mermaid
flowchart TB
  subgraph G["全局内存（IR 里的地址空间）"]
    A1["数组格子：数组 / 行 / 列"]
    O1["对象属性：实体 / {位置、可见性、属性、组成员}"]
    M1["消息：类型 / 目标"]
    S1["脚本激活：根脚本"]
    P1["物理对象：实体 / {刚体、力、关节}"]
  end
  B1["块（摘要表）"] -- 读/写 --> G
  HOST["宿主（外部写入端口）"] -- 写 --> G
```

物理对象由宿主经物理端口提供（乙），引擎不链接 physics_RT。

#### A.2.4 外部输入

宿主对脚本的每一种写入都要**声明成端口**（乙 §B.2）：写哪些地址、什么时候写。今天这些写入散在各处，统一靠 `note_script_write()`（一个进程级全局计数器）宣告，见 §C.2 的 B 部分。声明之后：

- 分析知道这个字段有“宿主”这个改动来源；
- 运行时宿主写入经引擎 API，**精确标记**被写的字段，不再全局作废。

#### A.2.5 初始值

每个状态字段在 IR 里有两份值：**文件初值**和**锚点值**（A.1）。分析用锚点值做常量；宿主可以按规则要求在锚点把一部分字段写回文件初值（今天只有 Sequencer 计数和接近倒计时，推广与否见问题 Q6）。

### A.3 BB 行为摘要表

#### A.3.1 用到多少种原型

2026-12-18 普查，数据在 `D:/repos/BallanceMMO/.local-tools/work/SENG/census/`，`SUMMARY.md` 是汇总：
- 方法：SimTool 的诊断模式 `--proto-census`，补丁在 `apply_seng_census.py`，只打在 `BallanceMMO-sdiag` 临时 worktree 上；
- 时刻：每关加载后走到会话世界的锚点（约第 540 帧，任何区段激活之前）；
- 遍历完整：每关遍历到的块数 = CK context 里的行为数，没有走不到的；
- 分组：(a) 参与回滚的根脚本，直接调用 `script_replay::select(context, true)` 选出；(b) 其余全部。

```mermaid
flowchart LR
  ALL["L1–L13 全部<br/>181 种原型<br/>114 个不同的根脚本<br/>每关约 4400–5100 个块"] --> A["(a) 参与回滚<br/>53 种原型<br/>23 个不同的根脚本<br/>每关 12–45 个根"]
  ALL --> B["(b) 其余<br/>173 种原型<br/>91 个不同的根脚本"]
  A --> ONLY["只在 (a) 出现：8 种<br/>Set Physics Hinge / Slider / Ball Joint / Spring、<br/>Physics Impulse、Particle Systems [Planar]、<br/>TT ProximityVolumeControl、Play Global Animation"]
```

- **181 种原型在 Ballanced BuildingBlocks 里全部按 GUID 找到源码**，无头引擎全部注册、全部有执行函数。
- **83 种有行为回调**（(a) 里 31 种），几乎都用“全部消息”掩码。
- **参数运算：**
  - 图里的参数运算有 1 195 个，11 种运算；
  - “Op”块里的运算 21 种；
  - 合起来 25 种运算、75 种（运算，类型）组合；
  - (a) 里只有 6 种运算、8 种组合。
- **延迟链接：** 89 293 条链接里有 4 561 条带延迟，(a) 里 403 条。延迟值见过 1–6 和 10；`Gameplay_SectorManager` 根上有一条延迟 4。
- **共享输入：** (a) 里有 24 个；“this” 输入 0 个；目标参数里没有来自“this”的，也没有共享的。
- **锚点时没有任何 (a) 根脚本是活跃的。** 活跃的只有 `Event_handler`、`Sound_Manager`、`Gameplay_Ingame` 和四个火焰脚本。

**(a) 的 53 种原型就是第一版摘要表的工作量。** 按它们碰什么归类：

```mermaid
flowchart TB
  subgraph L["逻辑和流程（18）"]
    l1["整数 / 布尔：Binary Switch、Identity、Nop、Sequencer、<br/>Switch On Parameter、Parameter Selector、Wait For All、<br/>Test、Iterator、Iterator If、Group Iterator、Calculator、Op"]
    l2["浮点 / 时间 / 随机：Delayer、Per Second、Interpolator、<br/>Bezier Progression、Random"]
  end
  subgraph C["脚本控制（3）"]
    c1["Activate Script、Deactivate Script、Send Message"]
  end
  subgraph D["数组（4）"]
    d1["Get Cell、Set Cell、Row Search、Get Key Row"]
  end
  subgraph S["传感（3）"]
    s1["TT Scaleable Proximity、Box Box Intersection、TT SpeedOMeter"]
  end
  subgraph O["对象（12）"]
    o1["Set Position、Rotate、Set World Matrix、Scale、Set Parent、<br/>TT Set Dynamic Position、TT Restore IC、Restore IC、<br/>Show、Hide、Add To Group、Set Diffuse"]
  end
  subgraph P["物理（8，经物理端口）"]
    p1["Physicalize、SetPhysicsForce、Set Physics Hinge / Slider /<br/>Ball Joint / Spring、Physics WakeUp、Physics Impulse"]
  end
  subgraph V["表现（5，不影响模拟）"]
    v1["Particle Systems [Planar]、Wave Player、<br/>TT ProximityVolumeControl、Pitch Control、Play Global Animation"]
  end
```

各类实例数最多的：Binary Switch 684、Physicalize 581、Identity 467、SetPhysicsForce 463、Set Physics Hinge 438、Get Cell 430、TT Scaleable Proximity 340（13 关加总，以锚点时的副本为准）。

**由此带来的判断：**
- **布局模式（E1–E2）需要两部分摘要：**
  - 这 53 种的**完整**摘要；
  - (b) 里能碰到 (a) 的原型的**“对外影响”**那一半（A.4.1）：激活谁、经输入写谁、发什么消息。
  其中“表现”类 5 种只需要列出自己的状态字段，不需要核函数也能做布局。
- **编译执行（E5）：** 第一批候选是“逻辑 / 流程”里的整数类、“脚本控制”和“数组”，约 20 种。**“三种构建都逐位一致”是按名字估的，没核对。**
  - Test、Calculator、Identity、Op、Parameter Selector 的参数类型按实例而定，可以带浮点。
  - (a) 里的参数运算大多是**按名字找对象**：Get Object By Name 66 个、Get Name 103 个、Get Current、Get Script，另有 Convert 9 个、Multiplication 13 个（类型组合按实例，没拆到 (a)）。结果取决于场景里的对象名（`unique_part_names` 就是这个坑），返回值是对象引用和字符串（V 段）。
  - E1 按实例核对参数类型后再定第一批。
- **消息：** (a) 里 26 个 Send Message 块全在 `PE_Balloon Script` 一个根里，(a) 里没有 Wait Message 和 Call Script。按 A.5.2 的限制，第一版只有这一个根因为消息留在 CK 执行。
- **Particle Systems 进 (a)**，只是因为它的宿主叫 `P_Modul_18_Particle`，被 `P_` 规则选中。这说明按名字选的规则会顺带选进纯表现的脚本。规则表里可以把这类脚本标成“只布局、不编译”。
- **(b) 的 173 种**只在 Q7 选“IR 覆盖全部脚本”时才需要摘要，而且只需要“读写什么”这一半。变换要用到的查询主要是 Set Cell / Get Cell / Execute Script / Test 这几种。

#### A.3.2 一条摘要记什么

每个原型一条，按 GUID + 版本索引。按用户“规则进表项 + 具名函数”的规矩：表项里写清这个原型属于哪一类，判断逻辑放在具名函数里，不在调用处写例外。

```
原型 GUID / 名字 / 版本
来源       Ballanced 源文件:行；零售 DLL 名
读         pin[i]；作设置用的局部参数[i]；全局内存（由 pin k 定地址）
写         pout[i]；作状态用的局部参数[i]（+ 条件）；经输入写回源参数（少见，单独标）；全局内存
激活       会激活哪些输出、会不会自我保持（返回 ACTIVATENEXTFRAME）
脚本控制   激活 / 停用 / 重置哪个脚本（由 pin 定）
消息       发送（类型、目标）/ 等待（类型）
物理       建 / 删力、关节，Physicalize，唤醒
依赖       时间增量 / 随机数 / 渲染 / 声音 / 输入
回调       重置 / 激活 / 停用 / 加载 / 挂接时改哪些字段、改成什么
核函数     无 | 有；各构建的确认状态：未确认 / Ballanced 确认 / 零售确认
```

示例（从 Ballanced 源码读出，零售待确认）：

| 原型 | 状态字段 | 跨界副作用 |
|---|---|---|
| Binary Switch | 无 | 无 |
| Activate Script | 无 | 激活 pin 1.. 指向的脚本；下一帧生效；`Reset` 时重置它 |
| TT Scaleable Proximity | 局部 0（上次在不在范围内）、局部 1（倒计时） | 读两个实体的位置；写 pout 0（当前距离） |
| Sequencer | 2.0 版：pout 0 计数；1.0 版：局部 0 | 无；重置回调把计数清成 -1 / 0，但见下 |
| SetPhysicsForce | 控制器指针（局部，不透明） | 物理：建 / 删力 |

**摘要必须和调度规则一起看。** Sequencer 的重置回调会清计数（`Logics/Behaviors/sequencer.cpp:142`），可 BallanceMMO 实测脚本带重置激活时计数不变（`script_state.hpp` 开头的说明）。原因在调度：
- `Activate Script` 带重置调用的是 `CKBehavior::Activate(…, reset)` → `CKBehavior::Reset()`（Ballanced `CK2/src/CKBehavior.cpp:1204, 2222`）。它只做三件事：把链接延迟恢复到初值、清在途延迟链接、递归停用子块并清 IO，**不发回调**。
- `CKM_BEHAVIORRESET` 只在 `CKContext::Reset()` 里经 `WarnAllBehaviors` 发出（`CKContext.cpp:275`），也就是整个 CK 重置的时候。

所以“重置时改什么”要分两种：脚本重置（不调回调）和 CK 重置（调回调）。另外原型按**版本**分支：同一个 GUID，1.0 / 2.0 版的状态在不同字段，加载回调还会换执行函数（`CKM_BEHAVIORLOAD` → `SetFunction(Sequencer2)`）。摘要表的键必须是 GUID + 版本。

#### A.3.3 来源和确认

1. **Ballanced 源码**（`submodule/Ballanced/Source/BuildingBlocks`）是**假设**。
2. **零售原版 DLL** 是**标准**：
   - 零售端 L12/L11 用 verify 抓漏；
   - 原版和 Ballanced 不一致时，以原版为准，修 Ballanced（用户 2026-11-07 的规则：doyaGu 复刻和原版不同就是复刻的 bug）。
3. **普查**核对：普查里变过的每个字段都必须被摘要判成“会变”。

**没有摘要的原型一律保守：**
- 它的局部参数和输出全算会变，且可能经输入写回源参数；
- 全局内存读写不明；
- 它所在的根脚本**整体退回通用路径**：由 CK 执行，按完整布局快照（A.6）。
- 这个通用路径在引擎里，不在 BallanceMMO 里，所以 BallanceMMO 那边的旧遍历照样可以删（见 Q2）。

### A.4 分析

```mermaid
flowchart LR
  IR --> CP["常量传播<br/>（pin 来源、设置、锚点值）"]
  CP --> WS["写集合<br/>（摘要 + pout 去向 + 参数运算 + 端口 + 回调）"]
  CP --> RE["激活可达性<br/>（入口：启动、Activate Script、消息、端口）"]
  WS --> LAYOUT["状态布局：C / M / T / V"]
  RE --> LAYOUT
  WS --> DEP["改动来源图：谁改谁"]
  DEP --> MARK["改动标记规则"]
```

- **常量传播：** pin 的来源是设置、或是没人写的局部参数时，它就是常量。这样数组的行列、目标脚本、消息类型都能解出来。
- **写集合：** 每个参数字段的写者，取以下各项的并集：
  - 执行块的摘要；
  - pout 去向的拷贝（CK 写 pout 时传播到所有去向，跨脚本时就是“喂”，`script_feeds.hpp` 已有的观察）；
  - 参数运算输出（被**任何脚本**读时都会重算并写出）；
  - 宿主端口；
  - 重置回调。
- **激活可达性：** 从入口出发沿行为链接走。永远到不了的块，激活字和局部参数都是常量。
- **改动来源：** 每个根脚本一张表，列出能改它的来源：自己执行、被哪个脚本喂、被谁读了参数运算、哪个端口、物理事件、被谁重置。

**产物 1：状态布局。** 每个根脚本按 CK 遍历的顺序（与 `capture_behavior` 相同）排成若干段：

| 段 | 含义 | 快照时 |
|---|---|---|
| **C** 常量 | 已证明运行时不会被写 | 不读，锚点拍一次 |
| **M** 会变 | 可能被写 | 被标记过才读 |
| **T** 物理尾 | 力 / 关节控制器的状态（宿主物理端口提供） | 物理端口报事件才读 |
| **V** 变长 | 字符串参数、在途延迟链接 | 被标记过才读，长度可变 |

**产物 2：改动标记规则。** 形如“脚本 X 执行了 → 标记 X 的 M 段 + 被 X 喂的脚本 Y 的对应段”“端口 P 被写 → 标记它声明的地址”。

#### A.4.1 分析的边界：哪些能证明，哪些只能靠 verify

“常量”的结论只在下面这个边界内成立。一个参与回滚的根脚本 R，会因为 R 自己以外的原因改变，途径分三档：

```mermaid
flowchart TB
  subgraph G1["一档：图上看得见（只靠 IR）"]
    a1["别的脚本的 pout 写进 R 的参数（去向）"]
    a2["R 的参数运算被别的脚本读（读一次算一次，写去向）"]
    a3["常量目标的 Activate / Deactivate Script、Call Script"]
    a4["常量类型的消息 → R 里等消息的块"]
  end
  subgraph G2["二档：要摘要才看得见"]
    b1["目标在运行时算出来的激活（目标 pin 来自 Get Cell 等）"]
    b2["BB 经输入写回来源参数"]
    b3["BB 写数组 / 实体，R 之后读到"]
  end
  subgraph G3["三档：只有 verify 抓得到"]
    c1["没有摘要的原型做了二档的事"]
    c2["宿主没声明的写入"]
  end
```

- 一档和二档都由分析变成**改动标记规则**：“X 执行了 → 标记 R 的某些段”。
  - 目标算不出来时保守处理：标记所有可能的目标。代价是多拷几段，结果仍然正确。
- 三档的根脚本：
  - 已知含未知原型的，整体走通用路径（A.3.3）；
  - 其余的只能靠 verify 在跑到的场景里抓。
  - 这一档的大小，E1 用普查数出来：有多少 (b) 原型的块能碰到 (a) 的根。
- **“这一帧跑没跑”的信号：** CK 执行的根脚本，用它这一帧的标志位，也就是激活或下一帧标志。
  - 这和 OPC 用的观察是同一个（`reusable_root`）。
  - 区别在于其余全部由分析给出：改了哪些段、连带标记谁。
  - OPC 则要把整块和上一份记录逐字节比，再边跑边学复制方案。
  - 编译执行的根脚本，引擎自己知道哪些块跑了，可以只标记那些块的段。

### A.5 执行

#### A.5.1 三种执行方式（每个根脚本选一种）

```mermaid
stateDiagram-v2
  [*] --> CK执行: 默认 / 有未知原型
  CK执行 --> 编译执行: 全部原型有核函数且在本构建已确认
  编译执行 --> 对照: verify 开关
  对照 --> 编译执行
  CK执行: CK 执行（布局模式）\n状态在 CK 对象里\n快照按布局读指针
  编译执行: 编译执行\n状态在引擎结构体里\n快照 = 拷贝结构体
  对照: 对照\n两边都算，逐字段比
```

- **CK 执行（布局模式）**：图仍由 CK 执行，引擎只负责布局、标记、快照、恢复。不需要动浮点语义，零售可以第一个用上。普查里能省的大部分（没变却重做的约 0.86 ms/tick）都在这一层。
- **编译执行**：根脚本降级成**执行计划**（A.5.6），由引擎执行，状态在结构体里。
- **对照**：两边都执行，逐字段比（A.8）。

#### A.5.2 代理：接管入口块，不改图

**否掉的做法：把根脚本从“图”切成“函数”。** Ballanced 的 `CKBehavior::UseFunction()` 会直接 `delete m_GraphData`（`CK2/src/CKBehavior.cpp:117`），子块列表和链接一起没了，对照模式没东西可比，保存出来的图也不一样了。零售大概也是这样（SDK 的注释说图和函数二选一），没测。

**采用的做法：根脚本的图原封不动，只替换入口块的执行函数。**

```mermaid
flowchart LR
  ROOT["根脚本（图，CK 照常调度）"] -- "Start 链接" --> E["入口块<br/>SetFunction → 引擎入口"]
  ROOT -. "其他子块：CK 里永远不被激活" .-> X["…"]
  E -- "调用" --> PLAN["执行计划（引擎）"]
  PLAN -- "返回 ACTIVATENEXTFRAME / 0" --> E
```

- **入口块**是根脚本 Start 链接的目标块。Start 连着几个块，就全换掉：第一个是引擎入口，其余换成空函数。
- 用的是 `CKBehavior::SetFunction` / `GetFunction`。零售 SDK 导出了这两个函数，BallanceMMO 在零售上已经这么用过：随机块、`menu_keys`、`own_wake_guard`。
- CK 里其余子块的输入永远不会被激活，因为引擎不在 CK 里激活入口块的输出，所以它们不执行。
- **调度不变：** 根脚本还是同一个对象、同一个 id、同一个宿主和优先级。下面这些全由 CK 照原样处理：
  - 对象表顺序；
  - 下一帧激活 / 停用 / 重置标志；
  - `Activate Script` / `Deactivate Script`；
  - 区段激活。
- **不新建 CK 对象：** BallanceMMO 的 TSK 一步里，多建一个参数就挪了后面所有对象的 id。
- **重置怎么传到引擎**：CK 的脚本重置（`CKBehavior::Reset`）会清所有子块的激活和 IO，再打开根的 Start 输入。下一次执行根图时，Start 链接激活入口块，所以：
  - 入口块被调用、**而且输入 0 是活的** → 刚重置（或首次激活）。引擎按 A.3.2 的“脚本重置”规则重置结构体：链接延迟回初值、在途链接清空、子块停用、IO 清空，不调回调。
  - 入口块被调用、输入不活 → 普通的一帧（入口块靠上一帧返回 `CKBR_ACTIVATENEXTFRAME` 留着）。
  - `Deactivate Script` 不带重置只清根的激活位，入口块的标志留着，恢复激活后接着跑。这和 CK 对图的处理一样。
- **根脚本什么时候停用：** 照 CK 的规则，图里没有活跃子块、没有待处理链接、没有在等消息的块，根就停用（A.5.3）。入口块的返回值就是“编译图这一帧之后还活不活”：活就返回 `CKBR_ACTIVATENEXTFRAME`，不活就返回 0。入口块停用后，CK 照常让根停用，根的激活字和 CK 执行时一样。
- **限制（第一版）：** 下面这些根脚本留在 CK 执行：
  - Start 链接带延迟的；
  - 根图自己有输出的；
  - 含消息块或 `Call Script` 的。
  这些在 E5 用普查确认有多少。已知的消息块只有 `PE_Balloon Script` 一个根有（26 个 Send Message 全在它里面），(a) 里没有 Wait Message 和 Call Script。
- **零售待验证：** 入口块换了函数后，零售 `CK2.dll` 的调度和回调是否照常。E5 的第一件事就是测这个。

**混合模式**（编译脚本和 CK 执行的脚本混在一起）：
- **导出**：编译脚本里被别的脚本或宿主读的参数，每次执行后写回 CK 对象。写法和 CK 一样：写 pout 时同样传播到去向。
- **导入**：读别处的参数时走 CK 的读路径。来源是参数运算的，按 CK 的规则求值。
- **跨脚本激活**：经 CK 的 `Activate` / 下一帧标志，和原图一样。
- **数组、实体**：直接读写 CK 对象（它们不是引擎的状态）。
- **消息、`Call Script`**：第一版不编译。含有等消息块、发消息块或 `Call Script` 的根脚本留在 CK 执行；以后两端都编译了再说。消息状态今天也不在记录里（A.5.4）。

#### A.5.3 引擎要逐位复刻的 CK 规则

来源：Ballanced CK2（`18ad7610`）源码调研，全文在会话笔记 `ck-scheduling.md`（带文件:行）。下面都是 **Ballanced 的行为**；零售 `CK2.dll` 只有一条间接证据，就是零售客户端和无头引擎回放 Level 1 逐位一致。

**一帧的顺序**（`CKContext.cpp:327-345`）：

```mermaid
flowchart LR
  PRE["各管理器 PreProcess"] --> SC["待切换的场景"] --> OL["对象表更新<br/>（上一帧的增删）"]
  OL --> ACT["激活轮：处理下一帧<br/>激活 / 停用 / 重置标志<br/>（只处理宿主对象在表里的脚本）"]
  ACT --> MAIN["主轮：按对象表顺序<br/>执行每个对象的活跃脚本"]
  MAIN --> POST["各管理器 PostProcess<br/>物理步（CKIpionManager:422）<br/>消息投递"]
```

- **对象表的顺序和历史有关：**
  - 新对象按哈希表顺序追加；
  - 每次加入后按优先级降序重排，用的是照搬 MSVC `qsort` 的**不稳定**快排；
  - 同一对象的多个脚本用稳定的冒泡排序。
  - 结论：只能沿用实时帧记下的顺序，`script_replay::live_frame_order` 已经这么做（记忆 replay-script-order）。代理 BB 方案不改对象表，所以这一条自动保住。

**一个图内部的调度是一个栈**（`CKBehavior.cpp:2512-2768`）：

```mermaid
flowchart TB
  A["帧开始：按链接表顺序扫描<br/>先把所有活跃源关掉，再把目标打开"] --> B["栈初始化：活跃子块，按存储顺序，高优先级在上"]
  B --> C{"弹出一个块"}
  C --> D["执行（即使中途被停用了也执行）"]
  D --> E["它激活的输出沿链接触发目标：<br/>同帧链接 → 目标压到第一个优先级 ≤ 它的待执行项之上<br/>（同优先级后触发的先执行）<br/>延迟链接 → 进图的待处理表"]
  E --> F{"弹出次数 > 8000?"}
  F -- 否 --> C
  F -- 是 --> G["放弃剩下的"]
```

- 同一个块一帧内可以执行多次。
- 一个块的输出 0 接 A、输出 1 接 B（同优先级）时，**B 先执行**。
- **延迟链接：**
  - 计数存在链接上；
  - 每**执行一次所属的图**减一，不是每帧减一；
  - 计数中途再次触发会被吞掉；
  - 延迟 1 不会跨帧挂着。
- **块的返回值**只看第 0 位（`CKBR_ACTIVATENEXTFRAME`），其余都让块停用（包括 `CKBR_BREAK`）。
  - 引擎从不替块清输入。
  - 没有函数的块永远活跃，也就让它所在的图一直活着。
- **参数运算每次被读都重算，没有缓存。** 每次重算还会写它的输出去向。
  - 所以读的**次数和顺序**都算语义：随机数运算、时间增量运算。例如 `CKFloatRandomFloatFloat` 读两次 p1。
  - `SetValue` 会传播到去向，`GetWriteDataPtr` 不会。
- **消息：**
  - 帧内只是入队，到消息管理器的 PostProcess 才投递；
  - `Wait Message` 的输出在下一帧触发；
  - 块的“在等消息”标志也会让图一直活着。
- **回调**是同步的，按每个块的回调掩码过滤。RESET 只由 `CKContext::Reset` 发出（A.3.2）。
- **绕开调度的路径：**
  - `Call Script` 在调用块里面直接执行另一个脚本，不经对象表（`CallScript.cpp:62-118`）；
  - 物理碰撞监听块在物理步里激活自己的输出、写输出参数，效果在下一帧。

**对编译器的含义：**

```mermaid
flowchart LR
  R1["栈调度 + 8000 上限"] --> K1["执行计划逐条照搬 CK 的算法，<br/>不做任何“优化”式重排"]
  R2["延迟按图执行次数计"] --> K2["延迟计数是图的状态（结构体里一个槽）"]
  R3["参数运算按读求值"] --> K3["每处读都生成一次求值，<br/>次数和顺序与 CK 一致"]
  R4["消息隔帧"] --> K4["消息状态归引擎（或保留给 CK，见混合模式）"]
  R5["Call Script"] --> K5["跨脚本同步调用边进 IR"]
```

#### A.5.4 现有抓取没记录、但会影响后续执行的状态

调研对照了 `script_replay.hpp` 的抓取，下面这些今天**不在记录里**。今天大多靠“参与回滚的脚本用不到”来规避。引擎的布局要完整，至少要把它们列进 IR，并在分析里证明用不到或纳入快照：

- 块的“在等消息”标志；消息管理器的全部状态（等待表、每个对象上一帧的消息和等待计数）；
- 参数运算输出参数的值；
- 输入参数的来源和它的“禁用”标志（宿主变换会改来源，见 §B.3）；
- 属性参数；优先级；
- 延迟链接是否在图的待处理表里。今天按 `0 < 计数 < 初值` 推断，恢复时把源输出重新打开；代码自己把这算作“不精确”。
- 32 个以上的输入 / 输出，以及不透明的参数类型。

#### A.5.5 Ballanced 和零售可能不同的地方（未定）

- **`CKBR_OK` 的处理：** SDK 注释说“除非有输入活跃，否则停用”，Ballanced 是无条件停用。
- **没发的回调：** Ballanced 从不发 CREATE / DELETE / RESETINBREAKPOINT，可有 57 个块处理 CREATE、44 个处理 DELETE。
- **回调掩码位：** RESET 回调对应的位是 `0x1000`，和 READSTATE 同一位。
- **哈希表顺序：** 物理、消息、对象管理器的 PostProcess 优先级都是 0，先后取决于哈希表顺序；Ballanced 的哈希表遍历顺序是否和 2002 年的 DLL 一致，没有确定。
- **随机数：** 零售各 DLL 是否共用一个 `rand()` 状态，没有确定。
- **循环上限：** Ballance 文件里存的循环上限，没有确定。
- **SDK 头文件不能作独立证据：** 它们和 Ballanced 出自同一作者的重建，只能说明 mod 读的字段布局相同。

**三份重建对照出的分歧**（Ballanced、libnmo、ballance-tas，见 §8）：

```mermaid
flowchart LR
  R1["脚本重置时发不发块的 RESET 回调"] --- V1["Ballanced：不发<br/>libnmo：不发（物理块删除时例外）<br/>ballance-tas：发给子树每个块<br/>BallanceMMO 零售实测：Sequencer 计数不变 → 支持“不发”"]
  R2["同一对象增减相抵（净 0）的激活请求"] --- V2["Ballanced：什么都不做<br/>ballance-tas：照样加入对象表<br/>（注释引零售 CK2.dll 地址 0x2400c84d）"]
  R3["同帧链接循环上限"] --- V3["Ballanced：8000，超了放弃<br/>libnmo：8000，文件里的值可覆盖<br/>ballance-tas：80000，超了报错"]
  R4["同优先级的排序"] --- V4["Ballanced、ballance-tas：不稳定 qsort（和历史有关）<br/>libnmo：稳定插入排序"]
  R5["PostProcess 里消息和物理的先后"] --- V5["Ballanced：未定（哈希表顺序）<br/>ballance-tas：消息在物理之前"]
```

三份都源自重建，互相一致不能证明零售也是这样。只有零售实测说了算：
- **RESET 一条**已有零售证据支持 Ballanced 的“不发”；
- **净 0 一条**有逆向的地址，最可能是 Ballanced 错了，按用户规则要修 Ballanced；
- 其余三条要在零售上测。

这些都是 E5 之前要在零售上测的点。编译执行先在无头端做，零售默认只用布局模式（Q4）。

#### A.5.6 执行计划（“编译”的形式）

“编译”在加载时把 IR 降级成一份**执行计划**：块记录数组，里面已解析好状态在结构体里的偏移、核函数指针、链接表、延迟计数槽、参数运算的求值方式。不生成机器码，所以：
- 自定义地图也能用；
- 各平台结果一致；
- 不需要构建步骤。

真有某个热点脚本值得生成原生代码，再单独做（不在本计划里）。见 Q5。

**核函数**：每个原型一个 C++ 函数，直接读写结构体。还没写核函数的原型可以**转调**原版 BB 函数，但它的状态就留在 CK 对象里（这个块退回布局模式）。转调需要 IO 位和参数都和 CK 同步，代价和风险没有评估，先只作为过渡。

#### A.5.7 CK 不调度的帧：重放

回滚的重放帧不经 `CKBehaviorManager`。今天 `script_replay::execute_frame` / `execute_scripts`（`script_replay.hpp:2415-2500`）手工做三件事：
- 激活轮；
- 按记下的实时顺序执行；
- 宿主对象的待加入账本（“只处理宿主对象在表里的脚本”这条规则的复刻）。

这些是**通用的 CK 调度知识**，归引擎：

```mermaid
flowchart LR
  LIVE["实时帧之后<br/>after_frame()"] --> ORD["引擎记下这一帧的<br/>对象表顺序 + 待加入账本"]
  ORD --> RUN["重放帧<br/>run_frame(那一帧的记录, dt)"]
  RUN --> ACT["激活轮（同 CK 规则）"]
  ACT --> EXEC["按记下的顺序：<br/>CK 执行的根 → CKBehavior::Execute<br/>编译执行的根 → 执行计划"]
```

- 引擎接口加两项：
  - `after_frame()` 顺带记下顺序和账本；
  - `run_frame(frame_record, delta)` 执行一帧重放。
- 宿主只决定“重放哪一帧、什么时候”。
- **不归引擎的**：
  - PreSimulate 回调队列（物理块排进 physics_RT 的队列，今天在记录的队列段里），这是物理状态，经物理端口由宿主负责；
  - 变球集合的“休眠账本”（RC4），它是缓存，删。

### A.6 状态和快照

```mermaid
flowchart LR
  subgraph W["引擎实例（一个 CK context 一个）"]
    ST["状态：每个根脚本一个段表<br/>编译执行的：结构体"]
    GEN["改动标记：每段一个版本号"]
  end
  SNAP1["快照 t"] -- "共享没变的段" --> SNAP2["快照 t+1"]
  ST --> SNAP2
  GEN --> SNAP2
```

- **快照**：只拷贝自上一份快照以来被标记过的段；没变的段和上一份**共享**（按版本号引用）。这就是今天 OPC、保留来源、复制方案、副本缓存的统一形态，但它是**由分析证明**的，不是边跑边学。
- **恢复**：比较目标快照和当前状态的段版本，只写不同的段。
  - CK 执行的脚本经 `GetWriteDataPtr` 静默写；
  - 编译执行的直接拷贝。
  - 在途延迟链接照今天的规则重新上膛。
- **verify**：照样完整遍历并逐字节比，不同就报出路径键、字段、tick。
- **引擎自己的快照格式**以路径键标识，跨进程可比。宿主要旧格式就由宿主的适配层按布局顺序输出（§C.4）。

### A.7 浮点语义

同一个原型在三种构建里算出的浮点数可能不同。核函数必须和**本构建里 CK 会用的那份代码**逐位相同：

```mermaid
flowchart TB
  K["核函数（按算术策略模板化）"] --> P1["无头 collision-overhaul<br/>Ballanced BB：SSE，VxMath 可移植数学<br/>→ 和 Ballanced 同表达式、同编译选项、同 VxMath 函数"]
  K --> P2["零售 collision-overhaul<br/>原版 BB DLL：x87，精度字 24 位、首个凸包后 64 位<br/>→ 默认不编译执行，只用布局模式"]
  K --> P3["x87 分支<br/>无头软件 x87<br/>→ 用该分支的 x87 算术类型"]
```

- 只用整数、布尔、拷贝的原型（Binary Switch、Activate Script、Identity、Sequencer、Get Cell 读整数……）三种构建都一样。
- 涉及浮点的核函数：
  - 必须调用和 Ballanced BB **同一个** VxMath 函数，不能自己重写（求和顺序会变，见记忆 vxmath-accumulation-order）；
  - 每个构建单独确认，摘要表记确认状态。
- x87 分支和 collision-overhaul 分开（记忆 keep-pre-x87-bmmo）：核函数按算术策略模板化，x87 分支插它自己的算术类型，collision-overhaul 不受影响。

### A.8 引擎自己的验证

不依赖 BallanceMMO 的门禁：

```mermaid
flowchart LR
  L["关卡 L1–L13 + 测试场地<br/>+ 录好的输入"] --> R1["运行 1：CK 执行"]
  L --> R2["运行 2：引擎（布局 / 编译）"]
  R1 --> D{"逐 tick 比完整状态<br/>（按路径键）"}
  R2 --> D
  D --> OUT["第一处不同：tick、路径键、字段"]
```

- **两次运行对比**（无头）：同一份输入跑两遍，引擎的快照按路径键逐 tick 比。确定性已经由 BallanceMMO 的工作证明（x86/x64/Linux/ARM64 逐位一致）。
- **逐块对照**（进程内，零售也能用）：

```mermaid
sequenceDiagram
  participant CK as CK 调度（图照常执行）
  participant W as 包装函数（SetFunction）
  participant O as 原版 BB 函数
  participant E as 引擎核函数 + 调度器
  CK->>W: 执行块 b
  W->>E: 块 b 执行前的状态（IO、参数）
  E->>E: 核函数在副本上算一遍
  W->>O: 调原函数
  O-->>W: 返回值
  W->>E: 块 b 执行后的状态、返回值
  E->>E: 比：状态、返回值、激活的输出<br/>比：调度器预测的下一个块 = CK 实际的下一个块
```

  对照模式下，根脚本的图照常由 CK 执行，引擎把这个根里每个函数块的执行函数换成包装函数。包装函数调用原函数，原函数前后把块的状态交给引擎。这样可以分别检查：
  - **核函数**：同样的输入，结果逐位相同；
  - **调度器**：引擎预测的执行顺序，等于 CK 实际的顺序。

  每个块各比各的，不累积。比较时世界状态（数组、实体、物理）就是 CK 执行那一刻的真实状态，不需要“写缓冲”。用的技术和接管入口块相同（A.5.2），零售上也能做。
- **布局验证**：每次快照照样完整遍历，检查 C 段真的没变、没被标记的 M 段真的没变。

### A.9 线程和全局

- 每个 CK context 一个引擎实例，所有可变状态挂在实例上（用户 2026-11-13 的规则）。
- 摘要表是编译期常量表，只读，不算可变全局。
- 不再有 `script_write_counter()` 这种进程级计数器（§C.2）。

---

## 乙、宿主契约

宿主（BallanceMMO 的服务器世界、无头客户端、零售 mod；将来也可以是 TAS Studio）通过一个 C++ 接口用引擎。草图：

```cpp
namespace ckse {
    struct physics_port {              // 宿主提供：引擎不链接 physics_RT
        virtual bool read_force(CKBehavior*, force_state&) = 0;    // T 段
        virtual bool read_joint(CKBehavior*, joint_state&) = 0;
        virtual uint64_t generation(CKBehavior*) = 0;               // 物理尾变了吗
        // 编译执行时：建 / 删力、关节、Physicalize 经这里
    };
    struct transform {                 // 宿主声明的图变换（§B.3）
        kind what;                     // 改输入来源 / 换块 / 复制子图 / 固定常量 / ...
        path_query where;              // 用 IR 查询选中目标
        payload with;
    };
    struct port {                      // 宿主声明的外部写入（§B.2）
        std::string name;
        std::vector<address> writes;   // 写哪些字段 / 全局内存地址
    };

    class engine {
    public:
        explicit engine(CKContext*);
        void on_level_loaded();                               // 记文件初值
        build_report build(const host_rules&);                // IR + 分析 + 变换 + 布局 + 计划
        void write(port_id, const void*, size_t);             // 宿主写入：精确标记
        void after_frame();                                   // 实时帧后：按帧标志标记，记下对象表顺序和账本
        void run_frame(const frame_record&, float delta);    // 重放帧：激活轮 + 按记下的顺序执行（A.5.7）
        snapshot_id snapshot();                               // 只拷被标记的段
        restore_report restore(snapshot_id);                  // 只写不同的段
        void serialize(snapshot_id, sink&) const;             // 引擎格式（路径键）
        void walk_legacy(snapshot_id, legacy_visitor&) const; // 按 CK 遍历顺序给宿主适配层
        verify_report verify();                               // 完整遍历比对
        const ir& graph() const;                              // IR 查询
    };
}
```

### B.1 宿主规则表（`host_rules`）

- **选哪些根脚本：** 给出路径查询。BallanceMMO 今天按名字和宿主对象选：机关脚本、`Gameplay_SectorManager`、变球脚本，见 `script_replay::select`。
- **执行方式上限：** 每个根脚本可以是 CK 执行 / 编译执行 / 对照。
- **变换和端口：** 见下两节。
- **锚点写回文件初值：** 哪些字段要写回。

### B.2 外部写入端口

每个端口声明名字和写集合。宿主每次写入都经 `engine::write`，引擎据此精确标记。没声明的写入在 verify 下会被抓到：段没被标记，内容却变了。

### B.3 图变换

BallanceMMO 有一批改图的补丁，目的是让联机下各个世界算出一样的结果。这些补丁**不能删**，要改成声明式变换，由引擎在 IR 上统一施加：
- 布局模式下，引擎同时把变换落到 CK 图上（一处实现）；
- 编译执行时，变换直接进执行计划。

变换的种类（初稿，按 §C.2 的清单收敛）：

| 变换 | 例子（今天的实现） |
|---|---|
| 改输入来源到宿主变量 | 接近块的 ObjectA 改接到每人一个的私有帧（`proximity_union`） |
| 固定参数为常量 | 深度测试的阈值固定（`depth_test`）、检查点停用格子固定为 0（`sector_deactivate_pin`） |
| 改写全局内存地址 | 检查点格子拆成私有副本（`sector_cell_split`） |
| 换块 | 随机块换成确定性的（`headless_engine.cpp` 的 Random 块钩子） |
| 复制子图 | 每个玩家一份单元副本（`proximity_union` 的复制步骤） |
| 别名 | 力方块按与世界无关的名字编号（`force_block_alias`） |

---

## 丙、BallanceMMO 接入和清理

### C.1 接入点

```mermaid
flowchart TB
  LOAD["关卡加载完"] -->|"on_level_loaded"| E((引擎))
  ANCHOR["锚点：session_client.cpp anchor() / core_host.cpp ~4030-4126"] -->|"build(规则表)"| E
  LIVE["每个实时 tick"] -->|"after_frame + snapshot"| E
  REWIND["回滚"] -->|"restore + 重放帧"| E
  HOSTW["宿主写入：区段、接近保持、单元副本、重新绑定……"] -->|"write(端口)"| E
```

两个客户端和服务器世界各调同一个接入层（`game/` 下一份），不各写一份。

### C.2 删除清单

完整清单（每项带文件:行、宿主、匹配的图模式、找不到时怎么办）在会话笔记 `script-walks-inventory.md` 里（`collision-overhaul @ 617afd17`）。这里只放结论。

四类：
1. **缓存**：快照变成按标记拷段 / 拷贝结构体之后不再需要，直接删。
2. **查询**：只读的图遍历，改成 IR 查询，删掉遍历代码。
3. **变换**：联机需要的改图，**不能删**，改成 §B.3 的声明式变换；删的是手写的 CK 改图代码。
4. **宿主写入 / 初值**：改成 §B.2 的端口，或 §B.1 的“锚点写回文件初值”。

```mermaid
flowchart LR
  subgraph Q["查询 → IR 查询（删遍历）"]
    q1["array_reads 普查"]
    q2["script_feeds"]
    q3["force_block_alias"]
    q4["unique_part_names 的引用扫描"]
    q5["sector_placement 找复制块"]
    q6["manager_activations::record_pending"]
  end
  subgraph T["变换 → 声明式变换（删改图代码，规则留在规则表）"]
    t1["proximity_union：改接线、身份副本、单元副本"]
    t2["sector_deactivate_pin / checkpoint_phase / sector_cell_split"]
    t3["depth_test 固定阈值"]
    t4["tutorial_exit 时间系数"]
    t5["trafo_sets：每人一套变球脚本"]
    t6["sector_activation：检查点 Execute Script 置空"]
    t7["sector_placement：复制模块并停掉脚本"]
    t8["随机块换函数"]
    t9["sector_reset_guard"]
    t10["零售：menu_overlay / menu_keys / own_wake_guard"]
  end
  subgraph W["宿主写入 / 初值 → 端口"]
    w1["note_script_write 的 14 个调用处"]
    w2["Sequencer 计数、接近倒计时（锚点写回文件初值）"]
    w3["trafo 参考值 capture_trafo_reference"]
    w4["每 tick：接近帧位置、身份格子、Get Cell 锁存"]
    w5["区段推进 run_sector_pass、重放的激活"]
    w6["trafo_catchup、tutorial 出口、depth_test 规则"]
  end
  subgraph K["缓存 → 删"]
    k1["C.3 的七层 + BMMO_SLOT_CELLS + written_cells_memo"]
  end
```

要点：

- **已有三个小 IR**：`session::units::graph_model`（`session/mechanism_units.hpp:103`，由 `proximity_union::extract_model` 填）、`trafo_reference`（`trafo_sets.hpp:182`）、`script_slots::plan`。引擎的 IR 是它们的超集；`graph_model` 上的 `find_unit` 可以直接搬成 IR 查询。
- **选择规则全靠名字**（`P_` 开头且不是 `P_Extra`、`PE_`、`Gameplay_SectorManager`、变球脚本名）。这正是规则表里该放的 Ballance 知识，不进引擎。
- **变换类找不到图模式时**，今天的做法各不一样：有的记日志后不改关卡，有的直接结束会话（`proximity_union`、`trafo_sets`）。迁到规则表时，每项都要声明“找不到怎么办”（规则进表项）。
- **`note_script_write` 的 14 个调用处**只有一处（`place_slot_identity`）能按根标记，其余都推进全局计数。逐个改成端口后，全局计数器连同依赖它的缓存一起删。另有一批宿主写入不推进计数器，它们写的都是不参与回滚的脚本（检查点链、`Gameplay_Ingame` 等）；引擎接管全部脚本后，它们也要声明成端口。
- **初值只有三个来源**：`capture_trafo_reference`、Sequencer 计数、接近倒计时，都是在关卡加载后、脚本跑之前读活参数，没有一处读 `CKStateChunk`。它们统一成引擎的“文件初值”（A.1）。
- **服务器**不记回滚历史，只为重同步取可移植记录。所以 C.3 的缓存全在客户端（零售和无头）。服务器能从这套东西得到多少，没量过（Q8）。

### C.3 运行时缓存（七层 + 两个小的，全部删除）

| 开关 | 文件 | 它在边跑边学什么 | 由什么取代 |
|---|---|---|---|
| `BMMO_SCRIPT_REUSE`（OPC） | `script_record_reuse.hpp` | 根脚本安静就复制 t-1 的块 | 改动标记：没被标记的段共享 |
| `BMMO_REUSE_KEPT`（保留来源） | `script_slots.hpp` | 回滚后从最后一份已知记录复制 | 同上：段版本号 |
| `BMMO_COPY_PLAN`（复制方案） | `script_slots.hpp` | 复制时哪些部分要重读 | 状态布局（C/M/T/V） |
| `BMMO_SLOT_MEMO`（副本缓存） | `script_slots.hpp` | 单元副本没变就不遍历 | 副本也是 IR 节点，同样有布局和标记。**但副本的“基准 + 差量”图像段（`kSectionSlotImages`）是记录格式**，阶段 1 由适配层照旧输出，阶段 2 才可能去掉 |
| `BMMO_RESTORE_SKIP`（恢复跳过） | `script_slots.hpp` | 恢复时内容已相同就不写 | 恢复按段版本只写不同的段 |
| `BMMO_RESTORE_PLAN`（恢复方案） | `script_slots.hpp` | 恢复时只写方案里的新鲜部分 | 同上 |
| `BMMO_TRAFO_HELD`（变球保持） | `script_replay.hpp` `trafo_part` | 变球脚本停在建好的状态就不遍历 | 同上 |
| `BMMO_SLOT_CELLS`（第八层） | `proximity_union.hpp` `place` | 每人的格子没变就不重写 | 端口精确标记 |
| `BMMO_CELLS_MEMO` | `written_cells_memo.hpp` | 缓存 `array_reads` 的查询结果 | IR 查询结果在锚点固定 |

以上开关在代码里全部默认开（`BMMO_REUSE_KEPT` 的旧记忆写的是默认关，已过时）。

还有 `note_script_write()` 的进程级全局计数器（`script_record_reuse.hpp`）：它让上面每一层在任何宿主写入后全体作废，而且违反“新代码不加全局”的规矩。由端口精确标记取代。

### C.4 记录格式

可移植记录在线协议和日志里，本地记录在回滚历史里。分两阶段：

```mermaid
flowchart LR
  S1["阶段 1：引擎状态 → 适配层按 CK 遍历顺序输出<br/>旧格式（v6 本地 + 可移植），字节不变<br/>s23 严格回放 ALL SAME"] --> S2["阶段 2（可选）：引擎原生格式<br/>协议升级、重录参考集"]
```

阶段 1 守住“每步记录字节不变”，可以用现有全部参考数据（s23、LBM fd3g1、L6 pf_fd3g1_1、K7 捕获）验收。阶段 2 是否做，见 Q3。

---

## 5. 分步计划和门禁

引擎的步骤（E）和 BallanceMMO 接入的步骤（I）交错进行。每一步都要满足：
- 记录字节不变，或者写明理由；
- 带 `off | on | verify` 开关。

```mermaid
flowchart TB
  E0["E0 前端 + IR + 转储工具<br/>判据：IR 覆盖今天抓取的每个字节"] --> E1["E1 摘要表（L1–L13 参与回滚的原型）+ 分析<br/>判据：普查变过的字段全判成 M"]
  E1 --> E2["E2 布局模式快照 / 恢复 + 改动标记（引擎内）<br/>判据：引擎自测，两次运行逐 tick 相同"]
  E2 --> I1["I1 BallanceMMO 抓取 / 恢复改调引擎，旧格式字节不变<br/>删 C.3 七层缓存"]
  I1 --> I2["I2 宿主写入改成端口<br/>删 note_script_write 全局计数器"]
  I2 --> I3["I3 查询类遍历改成 IR 查询"]
  I3 --> I4["I4 变换类补丁改成声明式变换"]
  E2 --> E4["E4 先量：脚本执行本身（实时帧和重放帧）每 tick 多少 ms<br/>决定 E5 值不值（Q8）"]
  E4 --> E5["E5 入口块接管 + 执行计划 + 调度器 + 第一批核函数（无头）<br/>判据：逐块对照 0 差异"]
  E5 --> I5["I5 无头 / 服务器编译执行（按根脚本开）"]
  I5 --> E7["E7（可选）零售编译执行：逐原型零售确认"]
```

| 步 | 快速门禁（构建 + 单测 + s23 严格回放 + 线检查） | 完整门禁（快速 LBM、L6 重驱） | 零售 L12/L11 | 引擎自测 |
|---|---|---|---|---|
| E0–E2 | — | — | — | 两次运行对比 |
| I1 | ✓ | ✓（结果中性，但改了每 tick 的路径） | ✓（verify 跑一遍） | — |
| I2 | ✓ | ✓ | ✓ | — |
| I3 | ✓ | 每 3–4 步一次 | ✓ | — |
| I4 | ✓ | ✓（改了联机行为的实现） | ✓ | — |
| E5 | — | — | — | 对照 0 差异 |
| I5 | ✓ | ✓ | —（零售仍是 CK 执行） | ✓ |

**计时**：E2 / I1 之后，用 SDIAG 的 L6 配方（13 人，K=20，8000 tick，E 核）比开关 off / on 两组，报每 tick 脚本状态用时。普查的上限是 1.8 ms 降到约 0.3 ms，这是估计，没有测过。

---

**每步要守住的具体约束：**
- **I1（抓取 / 恢复改调引擎）：**
  - 适配层按 CK 遍历顺序输出旧格式，字节不变；
  - 恢复**只写今天会写的字段**。A.5.4 列的那些今天不记录的状态，这一步不写，只在 verify 里比，免得一步里同时改了行为。
- **I4（变换类补丁）：**
  - CK 对象的创建顺序不能变（TSK 的教训：多建一个对象，后面所有对象的 id 都会挪，参考集的行序跟着变）；
  - 进线协议的签名不能变：接近块签名进 `SessionReady`，摆放签名进 caps.placement。
  - 声明式变换落到 CK 图上时，必须按今天的顺序建同样的对象。

## 6. 风险和未验证的

- **零售原版 BB ≠ Ballanced 源码**：摘要表来自源码，只有零售 verify 能确认。
- **CK 调度细节**：同帧链接循环、上限、延迟、回调、消息隔帧，任何一处没复刻对，编译执行就会分叉。对照模式能逐帧抓到，但只限于跑到的场景。
- **未知原型和自定义地图**：退回通用路径能正确运行，只是慢。
- **根脚本切函数模式**在零售 `CK2.dll` 上是否可行，没有验证。
- **进程内对照**在零售上缺一个“执行前”的切入点。
- **普查只覆盖 L6 前 8000 tick**：其他关卡的活跃脚本（升降台、传送带、变球多的关）在 E1 补普查。
- **收益是估计**：0.86 ms/tick 的“没变却重做”是测出来的，能拿回多少要到 I1 之后实测。
  - 其中物理尾那部分要“有事件才读”，得让 physics_RT 给每个力 / 关节一个改动代号，这是一次引擎改动。
  - 上一版规划里“物理尾整局没变”的证据不足：不确定那段录像里有没有球真进过风扇的风力区。动手前要用一段确定有球被吹的录像核对。
- **编译执行的收益没测过**：今天的开销主要在快照和恢复，执行本身花多少没有单独测。服务器不记回滚历史，它能从编译执行得到什么，也是推测。所以先做 E4 的测量，再决定 E5（Q8）。

## 7. 要用户拍板的问题

每个问题先说背景，再给默认建议。结论定下来后写回这里。

**Q1 引擎放在哪。**
背景：引擎只依赖公开的 CK API。它要能编进两种程序：
- 零售 mod（x86，原版 SDK）；
- 无头 Ballanced（x64 / x86 / Linux / ARM64）。

将来 TAS Studio 也可能用它（快照脚本状态）。

选项：
- (a) 新仓库，作为 BallanceMMO 的子模块；
- (b) 放进 Ballanced；
- (c) BallanceMMO 里一个不依赖其他目录的子目录。

建议 (a)。放进 Ballanced 的问题是，引擎必须也能对零售 `CK2.dll` 工作，不能依赖 Ballanced 的内部。

**Q2 未知原型和自定义地图。**
背景：摘要表先只覆盖 L1–L13 参与回滚的脚本用到的原型。遇到没有摘要的原型（自定义地图常见），那个根脚本退回引擎里的通用路径：CK 执行、全部字段按“会变”快照。结果正确，只是慢，大约就是今天不带缓存的完整遍历。BallanceMMO 那边的旧遍历照样删掉，因为通用路径在引擎里。
问题：遇到未知原型时，只在日志里报一行，还是同时在游戏里提示玩家“这张图的脚本走慢路径”？

建议：只报日志，另外加一个普查工具列出缺哪些摘要。

**Q3 记录格式。**
背景：可移植记录在线协议和日志里，参考集（s23 等）按字节比。
- 阶段 1：引擎按 CK 遍历顺序给 BallanceMMO 的适配层喂数据，输出旧格式，字节不变。这样每步都能用现有参考集验收。
- 阶段 2：换成引擎自己的格式（按路径键，更小，跨进程可比），要升协议、重录全部参考。
问题：阶段 2 做不做，什么时候做？

建议：先做阶段 1。等编译执行（I5）稳定后再决定阶段 2。

**Q4 零售端要不要编译执行。**
背景：零售跑的是 2002 年的原版 BB DLL（x87，精度字先 24 位、首个凸包后 64 位）。我们的核函数要和它逐位一致，只能逐个原型在零售上确认，浮点多的原型很难。零售的大头开销是快照和恢复，布局模式就能拿到，不需要编译执行。
建议：零售默认只用布局模式。编译执行先在无头端和服务器做。零售以后逐原型确认，作为可选的 E7。

**Q5 “编译”的形式。**
背景：
- 方案甲：加载时把 IR 降级成执行计划，用 C++ 核函数解释执行。不生成机器码，自定义地图也能用，各平台一致。
- 方案乙：按关卡生成 C++ 源码，随程序编译。更快，但自定义地图用不了，构建也更复杂。

建议：方案甲。等计时证明某个脚本的执行本身是瓶颈，再考虑方案乙。今天的开销主要在快照和恢复，不在执行。

**Q6 锚点时是否推广“写回关卡文件初值”。**
背景：今天只有两类字段在锚点写回关卡文件里的值：Sequencer 计数（设计 9.26）和接近块倒计时（step Q）。原因是零售玩家进会话前在关卡里玩了多久，会让这些状态和服务器不同。引擎拿到每个字段的文件初值后，可以推广到参与回滚的脚本的全部“会变”字段。这会改变结果：进会话前已经在动的机关会被拉回初始状态。今天没写回的字段里，是否还有类似的隐患，没有普查过。
问题：推广，还是保持只写这两类？

建议：先保持只写这两类，同时在锚点打日志，列出“锚点值 ≠ 文件初值”的字段，拿数据再决定。

**Q7 引擎第一版管哪些脚本。**
背景：参与回滚的只有机关脚本、`Gameplay_SectorManager` 和变球脚本。但宿主写入和变换还会碰到不参与回滚的脚本：检查点链、`Gameplay_Ingame`、`Gameplay_Tutorial`、菜单。
建议：第一版只管参与回滚的脚本（快照、执行）；IR 和查询覆盖全部脚本，这样所有变换都能改成声明式。

**Q8 编译执行（E5 以后）做不做。**
背景：布局模式（E1–I4）已经覆盖普查里能省的大头，也就是快照和恢复。编译执行另外能带来三样：
- 快照就是拷贝结构体；
- 重放帧不经 CK、执行更快；
- 服务器的脚本执行变便宜。

但执行本身每 tick 花多少，今天没有单独的数，这三样都没量过。

建议：E4 先量（实时帧、重放帧的脚本执行时间，L6 配方），拿数再决定做不做 E5。

---

## 8. 相关项目（2026-12-18 调研）

```mermaid
flowchart TB
  subgraph N["doyaGu/libnmo（C17，MIT）"]
    n1["读写 .nmo/.cmo 文件"] --> n2["自己的 CK 引擎：调度器 + 670 种 BB 的 C 实现<br/>+ 图→字节码 VM（解释器对照）"]
    n2 --> n3["检查点：自管内存区的整区字节差量"]
    n4["libivp 物理（不用 physics_RT）"] --> n2
  end
  subgraph T["bzy-nya/ballance-tas（Rust，无许可证文件）"]
    t1["ballance-runtime：手写 Rust 的关卡流程 + 19 种机关状态机"]
    t2["tools/transfer：按“预制件指纹”从原版图里提取参数（不生成代码）"] --> t1
    t3["virtools-runtime：原版行为图解释器（可选）"]
    t4["自己的物理（x87 PC64）"] --> t1
    t1 --> t5["写时复制检查点（约 20–40 KiB，约 8 µs）"]
  end
  subgraph O["本设计"]
    o1["在活的 CK 对象上工作（零售 CK2.dll + 原版 BB DLL / Ballanced）"]
    o2["先分析（布局、改动标记），再可选地接管执行"]
    o3["逐块对照原版 DLL"]
  end
```

**libnmo** 是一套不依赖 Virtools 的完整重建：
- 能做的：直接读写文件；自带调度器（规则和我们对 Ballanced 的调研逐条一致，8000 上限也一样）；把图编译成字节码再执行，并用解释器对照。这和本设计的 A.5.6 / A.8 是同一个形状。
- 做不到的：
  - 不能在零售 `CK2.dll` 的活对象上运行；
  - 没有每种 BB 的读写摘要，除了自己的少数内建块，其余 BB 是不透明的 C 代码；
  - 所有“逐位一致”都是和它自己比（连续跑 vs 分叉 / 恢复），或者和另一套重建 NeMo2 比，没有和零售比过；
  - 自己的审计还有 468 / 590 项没关。
- 能借用的：
  - `data/virtools_building_blocks.json`：670 种原型的 pin / pout / 局部参数 / 设置的顺序、类型、默认值、标志，看来源是从真 DLL 导出的。可以拿来做摘要表的键和普查的对照。
  - 离线读文件：不开 CK 就能转储图，方便做工具。

**ballance-tas** 是单人 TAS 用的 Ballance 全栈 Rust 重写：
- 它的“编译”不是从图生成代码：
  - 转换器按预制件指纹（块数、类型、连线完全对上）认出原版机关，只提取参数，认不出就报错；
  - 机关逻辑是手写的 Rust 状态机；
  - 关卡包里不含任何脚本，有脚本的包会被拒绝。
- 它的强项是**端到端对零售的验证**：31 份 TAS 的整场物理和实体矩阵逐位对上零售，共 97 万帧。参考包 7.6 GB，不在仓库里。
- 做不到的：
  - 只能单人；
  - 自定义地图只能用原版预制件，或者走图解释器（遇到不认识的 BB 就报错）；
  - 脚本状态从没和零售逐块比过；
  - BB 里的浮点没有系统地按 x87 处理。
- 能借用的：
  - 它逆向零售 `CK2.dll` 得到的几条事实（带地址）：净 0 激活、待激活哈希表的布局和重排顺序、对象 id 分配；
  - 每个 BB 的数值细节（如 Threshold 遇到 NaN 时的分支顺序）；
  - `virtools-runtime/tests/session.rs` 的边界用例清单；
  - “第一处不同的帧”的整场对比方法。
  - 没有许可证文件，只能借事实，不能抄代码。

**对本设计的影响：**
1. 方向不用改：两家都没做“在零售活对象上工作”和“由分析得出快照布局”，这正是 BallanceMMO 的需要（多人、零售客户端、回滚）。
2. **A.3 摘要表的键可以用 libnmo 的 670 种原型数据做底**，再用我们的普查（181 种）核对。
3. A.5.5 新增的五条分歧，要在 E5 之前用零售实测定下来。
4. “编译”的形式（Q5）多了一个参照：libnmo 的图→字节码 VM 证明方案甲可行；ballance-tas 的手写状态机说明方案乙（按关卡生成代码）对自定义地图不友好。
