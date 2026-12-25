# 第二轮实现：CK API 的把手层（N1 的后半）

> **2026-12-24 起把手换成了 reCK2 自己的类：** 本文的“把手”是从另一份实现的类派生的对象，靠“字段规则”和 `sync` 跟着模块走；现在脚本的类在 `sdk/ck` 和 `src/classes`，直接读模块和松散记录，字段规则、布局断言和内联检查都没有了（[`conventions.md`](conventions.md)）。语义和对照的方法仍然有效。
>
> 状态（2026-12-20）：**这一轮做完了：H1 到 H10 全部推送。** 两关用扩展后的导出器导出（帧时间、调用时外面来源的值、上一帧的消息、类型下标、帧记录），新旧三代轨迹都三遍零差异；十九种块没改过的函数在重放里经把手执行，过了门的每次调用和记录相同；类型下标全部和 CK 相同；reCK2 自己的行为管理器驱动每一帧，下一帧的表、对象列表、激活那一遍、执行顺序都和记录相同。下一轮是编译线（N3），计划草稿在本机，什么时候开始由用户定。
> 用户已经回答了四个问题（见“用户的决定”）：头文件用 Ballanced 的；外面的输入可以按固定提交拉取；积木块、运算库、VxMath 的源码可以作构建输入；可以给导出器加记录、重新导出两份轨迹。下面的步骤已经按这些回答改过；按 Ballanced 头文件重做的事实调查做完了，结果在“调查的结果”一节，并已写进各步。
> 计划来自一次只读的调查：六份事实调查、三份互相独立的分步方案、一份审查；主会话又核对了其中的关键结论。标着“（调查报告的）”的是没有再核对过的。

## 这一轮做成什么样

```mermaid
flowchart LR
  BB["积木块源码<br/>（外部输入，不改）"] --> H
  HDR["Ballanced 的 CK2 / VxMath 头文件<br/>（外部输入，按固定提交取用）"] --> H
  subgraph CK["reck2_ck（可选目标）"]
    H["把手：CKBehavior、IO、Link、<br/>ParameterIn / Out / Local、Operation、<br/>ObjectDeclaration、BehaviorPrototype、<br/>CKContext、几个管理器"]
    VM["每个 CKContext 一个 VM：<br/>对象表、类型表、原型、<br/>共用的 CKBehaviorContext"]
  end
  H --> VM --> CORE["reCK2 核心库<br/>（第一轮已有）"]
  TR["对照轨迹（只在本机）"] --> RP["oracle-replay：<br/>回放的核函数 + 真的核函数"]
  VM --> RP
  CORE --> RP
```

**完成的标准：** 在两份本机轨迹的重放里，挑出来的积木块不再回放，而是让没改过的源码经把手真的执行；每次真调用的返回值和它改动的状态项，和轨迹里记的逐项相同，零差异。同时第一轮的三遍对照保持零差异。

第一轮只验证了“执行一个根脚本”。这一轮要第一次用真实数据验证的是：

- 把手上的读写（IO 的激活位、参数的取值和写值）；
- 参数的传播和取值时的运算求值；
- 传给积木块的上下文；
- 加载回调和积木块自己换执行函数；
- 从原型建出来的实例和文件里的实例是否相同；
- 所有根脚本放在同一个模块、同一个状态库里（第一轮是一个根一个模块）。

## 头文件：用 Ballanced 的（用户 2026-12-19 定）

用户先前的决定是“头文件你可以用Virtools-SDK-2.1里的”。调查发现它和别的目标撞在一起，用户随后改定为“用ballanced的头文件”。下面是当时查到的冲突，留作依据。主会话自己核对过的是：两处 `#error`、两套头文件里字符串和数组单元格的类型定义、数组块的源文件确实用了 `CKUINTPTR` 和 `const` 字符串、四份许可文件。“哪些文件编不过”和“布局相同”是调查里实际编译和导出布局得到的，主会话没有重做。

- **这份 SDK 只认 Windows 加 MSVC。** `VxMathConfig.h` 在别的平台或别的编译器上直接 `#error`。设计的目标是 64 位的 Linux 服务端。
- **64 位下数组块用不了。** SDK 的数组单元格是 `CKDWORD`（`unsigned long`，在 64 位 Windows 上是 32 位），放不下指针；Ballanced 的头文件把它改成了指针宽度的 `CKUINTPTR`。Ballance 的脚本大量用数组块。
- **Ballanced 的积木块源码是对着 Ballanced 自己的头文件写的。** 对着 SDK 编，有一批文件编不过（字符串类型的 `const`、`CKUINTPTR`、Ballanced 的 VxMath 新增的函数），其中包括所有数组块共用的那个文件。“用 SDK 的头文件”和“积木块源码不改”对这些文件不能同时成立。
- **在 MSVC 上，两套头文件给出的对象布局和虚函数表顺序完全相同**（32 位和 64 位都是；调查报告的，脚本侧的二十多个类逐个比过大小、成员顺序和虚表）。所以选哪一套不影响把手的设计，影响的是：哪些积木块能编、能不能上 Linux、许可。
- 许可：SDK 的自述是“仅供教育和研究，不得商用”，没有许可文件；Ballanced 的 CK2、VxMath、积木块、标准运算库都带 Apache-2.0 的许可文件。

现在的做法：

- **基准是 Ballanced 的 CK2 和 VxMath 头文件，取导出轨迹那次构建用的提交。** 把手层、积木块、运算库都对着它编，头文件不改。
- 头文件和外面的源码是构建时的输入：本机按路径给，CI 按固定提交拉取。**不拷进本仓库**（Apache-2.0 允许拷；现在没有拷的理由，等做新的 SDK 包时再定）。
- Virtools-SDK-2.1 只用来对照，它的任何东西都不进本仓库。“两套头文件都能编”这条临时规则作废。

## 每一步都要遵守的

- [`n1-core.md`](n1-core.md) 的“每一步都要遵守的”和 [`conventions.md`](conventions.md) 继续有效。两处例外在“构建形状”那一步写进 `conventions.md`：CK 的类在全局命名空间（头文件就是这样声明的）；头文件和积木块源码是构建时的外部输入，放在一个默认关闭的选项后面。
- 核心库和现有的四个 CI 任务不依赖任何外部输入，保持原样。
- 语言模式和编译选项按目标分：
  - reCK2 自己的代码 C++20，照旧。
  - 外面的源码（积木块、运算库、VxMath）放在自己的目标里，用导出轨迹那次构建的选项（MSVC 的整行是 `/DWIN32 /D_WINDOWS /GR /EHsc /Zi /O2 /Ob1 /DNDEBUG -std:c++20 -MD`，另外定义 `CK_LIB`、`VX_LIB`；不给 `/fp`，不给 `/Zc:__cplusplus`。`WIN32` 必须有：`CKDefines.h` 查的是它，不是 `_WIN32`）。头文件按外部头文件对待，对它们不开 reCK2 的警告。调查里用固定提交的头文件加这组选项编出来的机器码，和轨迹那次构建的目标文件相同（14 个候选块、运算库的两个文件、VxMath 的全部文件）。
  - **凡是包含 Ballanced 头文件的编译单元，`__cplusplus` 的取值必须相同。** MSVC 不给 `/Zc:__cplusplus` 时它是 `199711L`，头文件里的容器类据此选一套定义；带着这个选项编的文件看到的是另一套，同一个类在两边就不是同一个定义。所以 `src/ck/` 的文件和外面的源码用同一个取值，构建里加一条会失败的检查。
- 仓库里不放 SDK 的文本，不放轨迹里的数字和名字。真实轨迹只在本机跑，路径从命令行给。CI 按固定提交拉取头文件、积木块源码、运算库和 VxMath，编把手层和这一轮名单里的真块，在手写的图和手写的玩具轨迹上跑。每个用真实轨迹的检查，都要有一个用手写材料的 CI 版本。
- 每个“和真实数据对过”的说法沿用第一轮的做法：
  - 真调用前后各取一次图状态，差出来的那些项必须等于轨迹里这次调用的记录，返回值也要相等；
  - 不相等时按原型计数，报第一处，然后把记录里的值装进去，免得一处错引出一串；
  - 每一步做一次故意改错的反证，结果写进报告，不进仓库。
- 完成标准必须是能数的规则。不写“每处差异都解释了”“写出结论”这种没法检查的话。
- 按项而定的规则写成表项加具名函数：
  - `RealBlocks`：哪些原型用真的函数（GUID、版本、源文件、入口）。
  - `real_gate(调用)`：这次调用能不能真跑；不能时给出原因（不在名单里、函数不是原型的、输入的来源在轨迹之外、输入由运算喂、有轨迹不记内容的项、要帧时间、要世界对象、根被重写过而块里有自己的堆状态）。报告按原因计数。
  - `FatalStubs`：积木块或运算库链接时要、这一轮不实现的外部符号（CK 里和世界对象有关的那些），统一指到一个报告后终止的函数。每一步报告表里有哪些。VxMath 的数学函数不在这里：需要的 VxMath 源文件从固定提交直接编进来（见 H3）。运算库链接时要的、和世界对象有关的符号在这里。
  - `KnownExceptions`：没改的积木块自己带的可变全局（Calculator 的解析状态和按版本选的运算表、Test 的函数表、C 运行库的随机数等）。调查和对 2002 年原版 DLL 的反汇编确认的清单：Calculator 的解析和求值都跑在文件级全局上（每次求值从实例装进去），乘方那一项全进程共用，在附着和加载回调里按版本改写；Test 的函数表在原型函数里填好，之后只读；运算库的 `_p` 只写不读（编出来的代码里没有读它的指令），数值的临时量只在输入没接时读，真正共用又会被改的只有输入没接时用的那个备用对象数组；C 运行库的随机数序列。原版 DLL 也是这样，不是复现版带来的。块的规则挡不住、只记在这里的：Calculator 求值出错时（除以零、负数开方、`LN` 0、浮点数取 `.X` 等）`EvalNode` 不写那个 `float[3]`，浮点结果写进向量输出时后两个 `float` 没写，没初始化的栈上字节照样经 `SetOutputParameterValue` 进输出（不求值就看不出来）；`CreateNodeStack` 不查结束时的状态，缺操作数的表达式（`A+`、`-`、`SIN(`）照样解析成功，`EvalNode` 读到节点数组下界之外；一次成功的解析之后再失败一次，`nb_node` 留着旧的计数而 `node_stack` 是空指针，字面上就是 `#####` 的表达式于是跳过解析、从空数组求值。reCK2 自己的代码没有可变全局；进程级的登记表（类表、声明表）启动时填好之后只读。有真块在跑的时候一个进程只跑一个 VM。
- 这一轮不做的抽象：没有调用者的东西不写（销毁和拷贝的哈希顺序、注销、延迟销毁等留到有调用者的那一轮）。

## 步骤

每一步写明要做的东西、依赖什么、完成标准。前一步没过，后一步不开始。

### H0 事实和决定（只有文档；主会话做）

- 把“要用户决定的”发给用户，不等回答。（已做；回答见“用户的决定”。）
- 核对轨迹那次构建用的输入（已做，见“调查的结果”；实验树里 CK2 源文件的本地改动是读出来的结论，没有用干净的构建跑过，留给 H9）。
- 把 [`../spec/ck-api-map.tsv`](../spec/ck-api-map.tsv) 和 Ballanced 的头文件对一遍，以头文件为准。（已做：表里 227 行全部和固定提交的头文件一致；要加的行跟着实现它的那一步加。）
- 记下内部的定法：一个 CK 对象编号对应一个把手对象，归 VM 所有；字段规则见 H5；加载规则见 H7。

### H1 一个轨迹一个 VM（只动核心和重放工具；不依赖任何回答）

- 一份轨迹的所有根脚本进同一个模块、同一个状态库，按文件里的顺序重放。两个根共用的条目、跨根的参数来源和去向，第一次在真实数据上跑。
- 轨迹里记的对象编号进每个 VM 一张的对象表；每个所有者、每个在根之外的来源都经它解析。
- 结构重写发生在共用的模块里：要处理条目重新编号。
- 轨迹里“外面改的”那些记录按来源分类：是别的根的传播造成的（状态库里已经是这个值），还是真的来自外面。
- 帧标志的检查（现有的文件就能做，不用改导出器）：每个 tick 开头调一次“每帧开头”，预测“上一帧执行过”标志的清除，和轨迹对比。（计划时以为有少量记录的标志留着没清；那是数它们的脚本的错，见下面的结果。）
- 完成：
  - 共用模式下三遍对照零差异，报告根数、执行数、调用数、遇到的共用条目数；
  - 帧标志报告给出预测对的清除数，以及每一个留着没清的情况和它的原因（原因可能在参考实现里，也可能在实验树对 `CKBehavior.cpp` 的本地改动里，两边都要查）；有一个原因没找到，就不能说“每帧开头已验证”，只能列为没验证（结果：没有留着没清的情况）；
  - 共用模式通过之后，一个根一个模块的模式退役，后面的步骤只跑共用模式。
- 结果（H1 实现时）：
  - 共用模式下两份轨迹三遍零差异，一个根一个模块的模式已经从重放工具里去掉。做法写在 [`../spec/oracle-trace.md`](../spec/oracle-trace.md) §8：对象表按 `CK_ID` 找条目，根脚本销毁时放手，结构重写时按位置取下别的根脚本的镜像、重建状态库再写回去。两份数据里没有两个活着的根脚本共用走法里的条目；跨根的引用是参数的来源和去向（输入参数的来源、输出参数的去向指向别的根脚本走法里的局部参数）。第 0 遍把每个结构块的每个引用字段从模块里读回来，和行里写的 `CK_ID` 对照（不经过写入的代码），走法之外的引用也在内，并且要求它指向的正是对象表里这个 `CK_ID` 的条目；第 0 遍最后再扫整个模块，每个活着的、不是原型的条目都要是它自己的 `CK_ID` 在表里的条目，所以“一个 CK 对象一个条目”有了会失败的检查（引用造一个同 `CK_ID` 的第二个条目、或者让先前的引用者留着旧条目，这两种故意的改法两份轨迹都不通过第 0 遍）。
  - 帧标志：两份轨迹里，每条检查过的记录开头，状态库里每个行为标志项的 `EXECUTEDLASTFRAME` 都和 CK 的一样：执行置过的位，在同一个根脚本的下一条记录之前都清掉了，别的位没有被清。不一样的情况（漏清、留着、记录之外置位、只在状态库里有）每一种都算这条记录的开头差异，进 `RESULT` 和退出码。计划时数出来的“留着没清”的记录是数它们的脚本的错（它在第一条 `call` 或 `end` 行才看状态，没有块调用时看到的是执行自己在 `p` 行里置的位）。数据验证的只是上面这一点；清除放在 tick 变的时候（而不是每条记录之前）只来自源码（`CKContext::Process` → `CKBehaviorManager::PreProcess`），两份数据里没有一个根脚本在同一个 tick 里执行两次，分不出这两种放法；仓库里的小例子有这样一个根脚本，把清除放到每条记录之前它就失败。从结构块开始的记录不检查；激活那一遍、下一帧激活、一帧里执行哪些根脚本仍然没验证（H10）。
  - 第四条（区分别的根脚本的传播和真的来自外面的写入）没有做到，用这种轨迹也做不到：重放的核函数只写正在执行的根脚本自己的 `c` 行，不传播，所以别的被跟踪的根脚本的块写进这个根脚本条目的值也算“没有预测到”。“已经在状态库里”在这两份数据里正好就是每帧开头的清除。要分开，得有真正的传播（H5）或导出器多记的记录（H9）。

### H2 状态库：条目从创建起就有状态（只动核心；不依赖任何回答；两次提交）

- 第一次提交：
  - 条目创建时就有状态，一直留到销毁。按根的遍历只剩下一个用途：决定图状态镜像和哈希的顺序。
  - 状态跟着编辑走，每条规则一个具名函数，注明 Ballanced 的出处：新条目的初始状态；删掉一条正在延迟队列里的链接；`SetOwner` 改写“自己”参数；`SetType` 重置值；加链接时清“在延迟队列里”。
  - 地址规则：一个值的地址只在它的大小变了或条目销毁时才变；建别的条目、加脚本、同样大小的恢复都不动它。名字同样。不依赖标准库里没有保证的行为，用测试断言地址。（Calculator 会把输入参数的指针存在自己的堆结构里跨调用使用，所以把手和它指的东西必须一直不动。）
  - `Values::data_changed` 里不能在调用拷贝函数或运算函数的前后一直握着某个参数的引用或迭代器。
- 第二次提交：第一轮对“没有状态的条目”的保守跳过去掉（它们现在有状态了），规格相应改。**这次提交改了调度器的行为，只有单元测试覆盖，报告里要写明。**
- 完成：每次提交之后，两份轨迹的三遍对照零差异，固定的程序哈希和玩具轨迹不变；每条编辑规则一个测试；地址测试在测试集里。
- 结果（H2a 实现时）：
  - 状态库按条目编号存，条目从创建起有状态到释放为止；模块的编辑之后调 `Store::sync` 给新条目初始状态、去掉释放的条目的状态。按根脚本的块、`ScriptState` 和结构版本号的检查都去掉了，结构重写不再重建状态库。做法写在 [`../spec/graph-bytecode.md`](../spec/graph-bytecode.md) §8.1。
  - **调度器的行为没有变**：在 H2b 之前，读状态的接口只看得到登记过的根脚本的走法走到的条目（`Store` 的 `find` 里一个条件），所以第一轮的保守跳过照样生效，`interp_test` 没改；`value_test` 只改了类型的初始化（`TypeDesc` 去掉了“是否变长”），另加一例传播途中改去向列表（审核后补的）。H2b 去掉这个条件。
  - 编辑规则在 `include/reck2/state/edits.hpp`（`AddSubBehaviorLink`、`RemoveSubBehaviorLink` 两种、`CKParameter::SetType`、`SetAsMyselfParameter`、`CKParameterLocal::SetOwner`、`CKBehavior::SetOwner`），状态那一半是 `Store` 上的具名函数，`SetType` 的决定是 `TypeRegistry::retype`（类型另记它的类）。还没有状态规则的编辑列在 §8.1。
  - 地址：状态记录放在只在末尾增长的 `std::deque` 里，所以记录不动；值的字节不动靠的是同样大小原地写；模块的条目也改放在 `std::deque` 里，名字不随别的条目的创建移动。`Values::data_changed` 每一步按位置重新读去向列表，`copy_value` 不在复制函数之后再读模块里的条目。
  - 重放工具：每个结构块都核对别的已经装好的根脚本的镜像装前装后相同（代替第一轮的重建）。
- 结果（H2b 实现时）：
  - `Store` 的 `find` 里“登记过的根脚本的走法走到”这个条件和记它的字段一起去掉了：每个活着的条目的状态，调度器、值模块和镜像都读得到。读起来没有状态的只剩空把手、失效把手、种类不对的把手和上次 `sync` 之后才建的条目；登记根脚本只决定能不能取它的镜像。规格 §8.1、§8.3、§8.4、§9 和 [`../spec/oracle-trace.md`](../spec/oracle-trace.md) 里游离条目的说法跟着改了。
  - **这次提交改了调度器的行为，只有单元测试覆盖**：`interp_test` 新加一例（按 `CKBehavior.cpp` 的 `FindNextBehaviorsToExecute`、`CheckIOsActivation` 写的期望）：`RemoveSubBehaviorLink` 留在起点 IO 列表里的链接被触发；`RemoveSubBehavior` 拿掉的块，有链接到它时被激活、压栈、执行；只经 `CheckIOsActivation` 到它时只设 ACTIVE、不压栈。`state_test` 里断言旧规则的两处改成新规则（走法之外的链接和参数有状态，镜像照旧不列它们）。两份轨迹的重放输出和 H2b 之前逐字节相同；把跳过临时放回去，新的一例失败，重放仍然零差异：这两份数据里没有这样的条目。

### H3 构建形状和第一个声明（要头文件和积木块源码作构建输入）

- 一个默认关闭的 CMake 选项。打开时，四份外部输入（CK2 的头文件、VxMath、积木块源码、运算库）各有一个路径变量；没给路径就按固定提交拉取。头文件按外部头文件对待（不对它们报警告）。这一轮的真实数据只在 MSVC 64 位上对（轨迹是这样的构建导出的）。
- 四份外部输入的固定提交（都是公开仓库，Apache-2.0）：`Swung0x48/CK2` `18ad76109020b81f8c25a3b8780474fff86ed96b`（2026-12-24 起，CK2 是 `3a58ad490cd05fd563e7940590264aaf3b9313f7`，积木块是 `9592598a3e53e559ed290f3bc3d7f52f6b4ba4be`，VxMath 是 `300c23a52be6ad32e5703b4121947a046f56f933`；2026-12-25 起所有提交只写在 [`sdk/inputs.txt`](../../sdk/inputs.txt)，看那里）；`Swung0x48/CKBuildingBlocks` `a9eb5d161707eafbc3d2403d1161512ab6b16107`；`Swung0x48/VxMath` `3c0fff40b38fe45f726d88d114940476efc3a101`；`doyaGu/CKParameterOperations` `85767adbdf70c327fcb9da9d179285a390bd6756`。
- VxMath 不用它自己的构建脚本（那个脚本要 SDL3）：只把链接真正要的源文件直接编进来，名单从 `XString.cpp` 和 `VxQuaternion.cpp` 开始，后面的步骤缺哪个加哪个。VxMath 的 SIMD 分发表不初始化：轨迹那次构建也没有初始化，走的是标量的那一套。
- `CKContext` 没有虚函数：reCK2 自己的上下文类从它派生，两边用 `static_cast` 转。布局用静态断言钉住，断言只在 MSVC 64 位下生效（数字是在那里导出的，别的平台的布局没有查过：`m_ID` 在 8、`m_Name` 在 16、`m_ObjectFlags` 在 24、`m_Context` 在 32；`CKObject` 40 字节，`CKBehaviorIO`、`CKBehaviorLink`、`CKParameterIn` 各 64，`CKParameter` 72，`CKParameterOperation` 96，`CKBehavior` 192）。
- 新目录 `src/ck/`。先做对象的构造：`CKObject` / `CKBeObject` / `CKBehavior` 的构造、析构和全部虚函数（没用到的指向 `FatalStubs`），这样成员函数才有对象可用。`m_ID`、`m_Context`、`m_Name` 是真的。
- 证明两条路走得通（走不通就在这一步换办法，后面不带着假设走）：
  - `CKContext` 到 VM：`CKCreateContext` 分配一个 reCK2 自己的、从 `CKContext` 派生的类，VM 挂在它上面；
  - 把手到条目：经 `m_ID` 和 `m_Context` 查 VM 的对象表（这也是 CK 自己的路）。头文件里的类加不了成员。
- `CKObjectDeclaration` 的设置函数、`CKBehaviorPrototype` 的声明函数（真的虚表）。
- 把 `Binary Switch` 的源文件单独编进来并链接过。
- 完成：
  - 这个文件链接通过；调它真的声明函数和原型函数，结果和两份轨迹里每个 Binary Switch 实例的结构行（名字、数目、参数类型、版本）相同，零差异；
  - 本机在一个新的构建目录里不给任何路径变量配置并构建一次，确认按固定提交拉取这条路是通的（平时本机用路径变量）；
  - 核心的 CI 任务没有变化；一个新的 Windows CI 任务按固定提交拉取外部输入，编把手层和 Binary Switch，跑它的测试；再加一个 Linux 任务（GCC 和 Clang）做同样的事。调查里 14 个候选块和运算库在 GCC 13、Clang 18 上对着固定提交的头文件不改就编得过；和真实数据的对照仍然只在 MSVC 64 位上做。

- 结果（H3 实现时）：
  - 构建：选项 `RECK2_CK`（默认关；关着时配置和构建与以前相同，原来的四个 CI 任务不变）。四个路径变量 `RECK2_CK2_DIR`、`RECK2_VXMATH_DIR`、`RECK2_BUILDINGBLOCKS_DIR`、`RECK2_PARAMOPS_DIR`，没给的用 `FetchContent` 按固定提交拉取，只取文件、不跑它们自己的 CMake（`SOURCE_SUBDIR` 指向一个没有 `CMakeLists.txt` 的目录，不初始化子模块）。运算库这一步还没有源文件进构建，只是和另外三份一起给出、一起拉取。全在 `src/ck/CMakeLists.txt`；2026-12-25 起 VxMath 的那一份移到顶层 `CMakeLists.txt`，默认构建也取它，核心库的排序要用。
  - 外面的源码（`BinarySwitch.cpp`、VxMath 的 `XString.cpp` 和 `VxQuaternion.cpp`）是一个对象库，编进 `reck2_ck` 这个静态库：在 MSVC 的 RelWithDebInfo 下用的正是 CMake 的默认选项（`/DWIN32 /D_WINDOWS /EHsc /Zi /O2 /Ob1 /DNDEBUG -MD`，C++20；新版 CMake 不再写 `/GR`，它是 MSVC 的默认），加 `CK_LIB`、`VX_LIB`、`WIN32`，关掉警告，头文件按 `SYSTEM` 包含。
  - `__cplusplus` 的检查：`src/ck/same_cplusplus.h` 在 MSVC 上强制包含进每个包含 Ballanced 头文件的编译单元（外面的源码也在内，靠的是 `reck2_ck_headers` 这个接口目标），`__cplusplus` 不是 `199711L` 就 `#error`。反证：把 `BinarySwitch.cpp` 带 `/Zc:__cplusplus` 编，在这一行失败。reCK2 自己的、包含这些头文件的单元用 `reck2_ck_warnings`（`/W4`，GCC / Clang 和核心同一组），不带 `/Zc:__cplusplus`；`/permissive-` 已由 `/std:c++20` 带上，不另写；`/utf-8` 不给（它改的是源文件字符集，外面的源码也没有给），所以同一个头文件里的内联函数在各个单元里是同一套定义、同样的编法。
  - `CKContext` 的构造函数会构造八个 `VxTimeProfiler`，它们的内联构造函数调 `Reset`；VxMath 的两份实现读墙上时钟（一份要 SDL3）。reCK2 在 `src/ck/vx_time.cpp` 里自己定义 `Reset`，把起点置零，不读时钟。
  - 对象：`CKObject`、`CKSceneObject`、`CKBehavior` 的构造、析构、`GetClassID` 是真的（`CKBehavior` 派生自 `CKSceneObject`，不是 `CKBeObject`）；其余虚函数都接到 `FatalStubs`。`m_Context`、`m_Name` 在构造时写，`m_ID` 由 `Context::add_behavior` 写成条目的 `object_id`（这一轮在 H6 之前不分配编号）；别的字段先是零，规则跟着读它的那一步（H5 起）。`CKBeObject` 这一步没有做：没有谁建它（所有者是轨迹之外的世界对象），没有调用者就不写。
  - 两条路：`CKCreateContext` 分配 `reck2::ck::Context`（从 `CKContext` 派生，里面是模块和“`CK_ID` → 条目 + 把手”的表），`CKCloseContext` 转回它再删；把手经自己的 `m_Context` 和 `m_ID` 找到条目，表里登记的必须正是这个把手（`tests/ck_test.cpp`）。
  - 声明和原型：`CKObjectDeclaration` 的设置函数和用到的取值函数，`CKBehaviorPrototype` 的六个 `Declare*`（虚表里的全部；`DeclareLocalParameter`、`DeclareSetting` 等第一个用它们的块再加）、`SetGuid`、`SetFlags`、`SetApplyToClassID`、`SetFunction`，两个描述记录的构造和析构，`CreateCKObjectDeclaration`、`CreateCKBehaviorPrototype`、`CKStrdup`、`CKDeletePointer`（`src/ck/declaration.cpp`、`objects.cpp`）。`reck2::ck::declare` 照 `CKGlobals.cpp` 的 `CKGetPrototypeFromGuid` 从声明建原型。`RealBlocks` 现在一行：`Binary Switch`。
  - `FatalStubs`（`src/ck/fatal_stubs.cpp`）：`CKObject` 的 15 个虚函数、`CKSceneObject` 的 3 个、`CKBehavior` 的 10 个，以及 Binary Switch 的执行函数调的 `CKBehavior::ActivateInput`、`ActivateOutput`、`GetInputParameterValue`（H4 实现）。
  - 布局的静态断言在 `src/ck/layout.cpp`，只在 MSVC 64 位下生效；另加了 `CKContext` 1992 字节。
  - 完成标准：新工具 `reck2-proto-check <轨迹>` 对每个原型在 `RealBlocks` 里的 `B` 行，比名字、版本、兼容类，以及输入、输出、输入参数、输出参数、局部参数各自的个数、每项的名字和参数类型，和声明及原型相同。两份本机轨迹上每一条 Binary Switch 的实例行都相同，零差异；把轨迹副本里一个实例的输出名改掉，正好报出一处差异。CI 用手写的 `tests/data/binary_switch.trace`：一份完整的轨迹（一次执行，里面一次 Binary Switch 调用，结尾镜像、`stats`、`endtrace` 都有），`check_trace.py` 自检通过，重放工具零差异，H4 的真块重放在 CI 上接着用它。行为标志、回调掩码、`fn=` 不在这一步比（H6、H7）。本机在新目录里不给路径变量配置、构建、测试过一次，按固定提交拉取是通的；本机 WSL 的 GCC、Clang 带这个选项也编过、测过。新的 CI 任务（`windows-msvc-ck`、`linux-gcc-ck`、`linux-clang-ck`）推送之后才看得到结果。

### H4 第一块真块在重放里执行

- 每个 VM 一个共用的 `CKBehaviorContext`；每次调用前改写它的 `Behavior`，不恢复（和 CK 一样）。
- 从 CK 的积木块函数签名到核函数的适配。
- 重放工具：真的核函数和回放的核函数登记在一起；加 `real_gate`、按原型的报告、不相等时的处理规则。
- 一份轨迹仍然只有一个 VM：重放工具自己的对象表（H1）和 `reck2::ck::Context` 里的表（H3）不能是两张各管各的表。带把手层构建时，模块、状态库、对象表各只有一份，把手和重放看到的是同一份；不带把手层构建时重放工具照旧能编能跑（核心的 CI 任务不变），只是没有真的核函数。
- 这一步实现 `CKBehavior::ActivateInput`、`ActivateOutput`、`GetInputParameterValue`（H3 里还是 `FatalStubs`），够 Binary Switch 用就行；`GetInputParameterValue` 经状态库取值，来源在轨迹之外或由运算喂的调用由 `real_gate` 挡下。
- 顺手还的账（H1、H3 的审计留下的，细节在本机笔记里）：`replay.cpp` 按职责拆开，轨迹的行读取器和 `reck2-proto-check` 共用一份；结构块写入失败时新条目的 `CK_ID`；对象表检查的计数位置。拆分不改行为，重放输出逐字节不变。
- `CKBeObject` 的构造和虚函数等到第一个要创建它的地方再做（H3 里 `CKBehavior` 派生自 `CKSceneObject`，没有东西创建 `CKBeObject`）。
- 完成：每一次过了 `real_gate` 的 Binary Switch 调用，返回值和改动的项与记录相同，零差异；整份图状态的对照仍然是零；被挡下的调用按原因列出；反证（故意激活错的输出）被报出来。带把手层的三个 CI 任务在手写的 `tests/data/binary_switch.trace` 上用真的核函数重放，零差异。

- 结果（H4 实现时）：
  - 一个 VM：核心新加 `reck2::vm::Vm`（`include/reck2/vm/vm.hpp`，只有头文件）：模块、状态库、类型登记表、核函数登记表、解释器、对象表（`CK_ID` → 条目和把手）各一份。`reck2::ck::Context` 拥有一个 `Vm`（替掉 H3 里它自己的模块和表）；对象表一行里的把手归这一行所有（`std::shared_ptr<void>`，核心不看里面），行被删掉（条目释放、`CK_ID` 之后会给别的对象）时把手跟着销毁，所以把手不会比条目活得久，也不会替一个重新发出去的 `CK_ID` 答话。把手按需建（`Context::behavior`），表里这一行的条目必须正是这个行为条目。重放工具不再有自己的 VM：带把手层构建时用 `Context` 里的那个（`CKCreateContext` 建的），不带时用一个普通的 `Vm`，两种由 `tools/oracle-replay/real_kernels_ck.cpp` / `real_kernels_none.cpp` 二选一编进来；重放自己的源文件不包含 CK 头文件。
  - 适配：`Context::kernel(CKBEHAVIORFCT)` 把积木块函数变成核函数，照 `CKBehavior::ExecuteFunction`：把共用的 `m_BehaviorContext.Behavior` 设成这个块的把手，调用之后不恢复；统计计数、计时、`__try` 不做。`CKBehaviorPrototype::GetFunction` 是真的。
  - `CKBehavior::ActivateInput`、`ActivateOutput`、`GetInputParameterValue` 移出 `FatalStubs`（`src/ck/behavior.cpp`）：经把手的 `m_Context`、`m_ID` 找到条目，在这个条目上建一个解释器的 `BlockContext` 做同样的事；`GetInputParameterValue` 按 `CKBehavior.cpp`、`CKParameterIn.h`、`CKParameter(Out).cpp` 的顺序返回错误，再把值整个拷进调用者给的缓冲区（CK 不传大小）。`FatalStubs` 里现在只剩三个把手类的虚函数。
  - 重放：每个 `RealBlocks` 行一个真核函数（`RealKernels`）。回放核函数照旧先核对这是记录里下一次调用的块，然后问 `real_gate`：原型有真核函数、门放行时跑真核函数，否则照旧写 `c` 行。门只看结构和状态库，不看这次调用的记录；挡下的原因按顺序：执行函数不是原型的（`fn=host`）；输入参数、它的共享链或真来源不在正在执行的根脚本的走法里，分“在别的活着的根脚本的走法里”（状态库里是那个根脚本上一条记录结束时的值，之后外面写的要等它下一条记录的 `x` 行才知道，可能过时）和“不在任何走法里”（轨迹不记它的状态）；真来源是运算的输出（H8 之前不求值）；真来源是不透明类型；真来源的值的长度不等于输入参数类型的默认大小（类型行的 `size`；块把值拷进一个这么大的变量）。真调用前后各取一次这个根脚本的镜像，值变了的项必须正好是这次调用的 `c` 行、值相同，返回值也相同；不同就按原型计数、列出第一处，把调用之前的值和记录的 `c` 行装回去、返回记录的返回值，所以一处错不会引出别的；这条记录也算有差异。工具输出里每个真核函数一行（调用数、真跑数、相同数、不同数、各原因挡下的数），不带把手层的构建不多输出任何一行。
  - 顺手还的账：`replay.cpp` 拆成 `trace_lines`（行读取，`reck2-proto-check` 也用它）、`structure`（结构块写入、读回、对象表检查）、`replayer.hpp`（记录模型和 `Replayer`）、`replay.cpp`（三遍）、`real.cpp`（门和真调用）；结构块的新条目一建就带着 `CK_ID`（`fill` 失败时不再留下 `CK_ID` 为 0 的条目）；对象表检查在比对之后才计数。拆分和真核函数是一起编的，没有单独编过只拆分的版本；不带把手层的构建（没有真核函数）在两份本机轨迹和两份手写轨迹上的重放输出和拆分之前逐字节相同，带把手层的构建除了新加的 `real:` 行也相同；`reck2-proto-check` 在两份本机轨迹上的输出逐字节相同。
  - 完成标准（数字只在报告里）：两份本机轨迹上，过了 `real_gate` 的 Binary Switch 调用全部和记录相同，零差异；被挡下的按原因列出（只有“来源不在这个根脚本的走法里”两种）；整份图状态的三遍对照仍然零差异，除了新加的 `real:` 行，输出和这一步之前逐字节相同；不带把手层的构建输出完全不变。反证两次（不进仓库）：让 `ActivateOutput` 激活另一个输出，每一次真调用都报出差异，装回记录之后别的计数不变（镜像差异 0）；让 `GetInputParameterValue` 不拷值（块总看到 TRUE），条件为假的那些调用报出差异，所以两条分支在数据里都出现，读值这一步确实被检验了。CTest `reck2_oracle_replay_real`（三个带把手层的 CI 任务都跑）在手写的 `tests/data/binary_switch.trace` 上要求一次真调用、相同、零差异；`ck_test` 加了一例 Binary Switch 自己的函数经把手跑（条件为假激活输出 1），和一例“把手跟着表里的行销毁”。
  - 没验证的：真调用改到这个根脚本镜像之外的条目（Binary Switch 只写自己的 IO，没有检查，H5 的 `check_fields` 会比所有由程序决定的字段）；把手的 `m_Name` 在结构重写改名之后不跟着改（没有块读它，字段规则在 H5）；共用的 `m_BehaviorContext` 里只写 `Behavior`，`DeltaTime` 等不和解释器同步（要帧时间的块在 H9）；Linux 上 CI 只有编译和手写材料的测试（审计时在本机 WSL 上用 GCC 和 Clang 的带把手层构建重放了两份本机轨迹，输出和 MSVC 的逐字节相同；主会话比过这几份输出文件）；`GetInputParameterValue` 的几种错误返回只照源码写：Binary Switch 不看返回值，轨迹和测试都看不出错误码或顺序写错，要等一个用返回值的块（H5）。

### H5 值经把手读写，和一条小的字段规则

- 候选的块：Streaming Event、Sequencer、Nop、Threshold、Counter（没换函数的实例）、Test、Identity、Parameter Selector、Switch On Parameter。最后的名单由能不能链接决定。
- `CKParameter` / `In` / `Out` / `Local` 的把手；取值、写值、拷贝、取数据指针这些虚函数接到 `value::Values`，值留在状态库里。数据指针的有效期按 H2 的地址规则。
- CK 内置参数类型的表（GUID、名字、派生自谁、大小、标志），每个 VM 登记一份，替掉重放里的空登记表。`CKParameterManager` 的查询（类型派生关系、GUID 和类型编号互查、类型描述，描述对象的地址不变）。
- 字段规则，按证据定大小：
  - 由程序决定的字段在做这个编辑的函数里当场写好。名单里的块经头文件的内联函数（`GetRealSource`、`GetValue`、`GetReadDataPtr`、`GetType`、`GetGUID`）直接读的是：`CKObject` 的 `m_ID`、`m_Name`、`m_ObjectFlags`、`m_Context`；`CKParameterIn` 的 `m_Owner`、来源指针（`m_OutSource` 和 `m_InShared` 是同一个联合）、`m_ObjectFlags` 里的共享位（`0x04000000`）、`m_ParamType`。`m_ParamType` 必须指向一个真的 `CKParameterTypeDesc`。Op 的回调另外读 `CKParameterOperation` 的两个输入和输出指针。
  - 状态位没有“发布”这一步。真块调用返回之后，从这个块自己的 IO 和输入参数把手上收回“IO 激活位”和“参数禁用位”。
  - 依据：Ballanced 的头文件里内联地写 `m_ObjectFlags` 的函数有五个（`CKBehaviorIO::Activate`、`CKBehaviorIO::SetType`、`CKBehaviorLink::SetFlags`、`CKObject::ModifyObjectFlags`、`CKParameterIn::Enable`），14 个候选块的目标文件一个也没有用到它们；内联地读状态位（IO 的激活位、输入参数的禁用位）的也没有；读到的只有共享位，它由程序决定（调查报告的；“没有写”和共享位那一项独立复核过）。这只对这一轮的块名单成立，不覆盖 mod。加一个本机的构建期检查：名单里的块的目标文件里一旦出现这五个函数，或者出现内联读状态位，就失败（看不内联时编出来的函数名单，或者反汇编）。
  - `check_fields`：重放里每次真调用的前后，把所有由程序决定的字段和状态库比一遍。
- H4 留给这一步的（审计的意见，主会话看过）：
  - 来源在别的活着的根脚本走法里的调用继续挡着（主会话 2026-12-20 定）：状态库里那个值可能过时，现在的轨迹没有办法证明它是对的；等 H9 的补充记录给出调用时的来源值再放开。报告里继续按原因列出个数。
  - `real_gate` 现在按输入参数一个一个看，文档写的是“按原因的顺序计第一个”；只有一个输入时两者相同。名单里有多个输入的块之前，改成真的按原因的顺序，或者把文档改成“每个输入参数按这个顺序”。
  - 来源值的长度现在和实例的输入参数类型比；块的缓冲区是按原型声明的类型开的。两者相同只因为 `reck2-proto-check` 比过。原型标志允许参数类型可变的块，按块的代码实际假定的大小挡，或者留在回放核函数上。
  - 每次真调用取两次整个根脚本的镜像（审计时量过一次，带把手层的重放明显变慢）。这一步量一下；太慢就每条记录取一次“之前”的镜像，再用每次调用的改动更新它。
  - `real:` 行经一个 512 字节的定长缓冲区输出，再加原因会被悄悄截断：加原因时改成 `std::string`。
  - `RealKernel::name` 的注释说是声明的名字，代码取的是原型的名字，取之前没有判空；`GateTexts` 可以是按枚举下标的数组；`Summary::diff_real` 和各行的“真跑减相同”重复；自由函数 `reck2::ck::entry_of` 只剩测试在用。碰到这些文件时顺手理掉，不为它们单独改。
- 完成：名单里的块零差异；每一条类型行和内置类型表相同，或者列为“由插件登记，不在内置表里”；`check_fields` 干净；落在别的块的项上的改动（传播）数目大于零，才能说“传播已验证”；反证（把去向的顺序倒过来）被报出来。
- 主会话 2026-12-20 对这条完成标准的裁定（依据是实现和两次审计的报告，主会话自己重放核对过）：
  - “把去向的顺序倒过来被报出来”用这两份数据做不到：被检验到的传播里每个输出只有一个去向。去向的顺序列为“没有用数据验证”，只由 `value_test` 检验；等有多个去向的输出被真块写到时（H8、H9 之后）再做一次这个反证。换成的反证（去掉每个输出的最后一个去向）被报出来了。
  - 计划里“真块返回之后从把手收回状态位”换成了“状态位从不写到把手上，把手上出现状态位就算不一致”；`check_fields` 每次真调用只比这次调用够得着的把手，每次编辑之后比全部把手。两条都接受。

- 结果（H5 实现时）：
  - 名单：九个候选块全部不改地编进来、链接通过，加上 Binary Switch 一共十个 `RealBlocks` 行（`src/ck/blocks.cpp`）。执行时用到的 CK 成员都是真的：`CKBehavior` 的 `IsInputActive`、`GetInputCount`、`GetOutputCount`、三种参数的个数和按位置取把手、`Get/SetOutputParameterValue`、`Get/SetLocalParameterValue`，`GetInputParameterValue` 改成照 `CKBehavior.cpp` 经把手走（`GetInputParameter` → 内联的 `GetRealSource` → 来源的 `GetValue`）；原型这边加了 `DeclareLocalParameter`、`DeclareSetting`、`SetBehaviorFlags`、`SetBehaviorCallbackFct`。只有回调里才调的成员（`SetFunction`、`GetVersion`、增删 IO 和参数、`SetName`、`SetType`、`CKDestroyObject` 等）进了 `FatalStubs`，等 H7 的回调。
  - 参数把手（`src/ck/parameter.cpp`）：`CKParameterIn`、`CKParameterOut`、`CKParameterLocal` 的对象就是头文件的类（`src/ck/handles.hpp` 里不加成员、不加虚函数的最终派生类，只为了写受保护的字段）。取值、写值、拷贝、取数据指针都经条目到 `value::Values`，值留在状态库里，数据指针指进状态库（H2 的地址规则）；`m_Buffer`、`m_Size` 不维护（没有内联的读者）。
  - 类型：CK 自己登记的参数类型按 `CKCallbackFunctions.cpp` 的 `CKInitializeParameterTypes` 列成一张表（`src/ck/types.cpp`：固定的类型、它登记的枚举和标志、CK2 自己给了参数类型的类、最后两个枚举，按它的顺序），建 `CKContext` 时登记进这个 VM 的 `TypeRegistry`（新加名字、标志和类型下标）；`CKParameterManager` 的类型记录由登记表生成，所以两边不会不同。`ParameterGuidToType`、两种 `IsDerivedFrom`、`GetParameterTypeDescription` 是真的；运算没有登记（H8）。渲染引擎、管理器和积木块 DLL 登记的类型不在表里。不带把手层的构建照旧不登记任何类型，输出不变。
  - 字段规则（`include/reck2/ck/context.hpp` 开头）：把手做出来时、以及每次编辑模块之后的 `Context::sync`（和 `Store::sync` 一样由编辑的人调），按条目写 `m_ID`、`m_Name`、`m_ObjectFlags`（条目的程序位，去掉 `NAMESHARED`：把手自己拥有名字的拷贝）、`m_Context`，参数再写 `m_Owner`、`m_ParamType`（类型记录，没登记的类型是 NULL），输入参数再按共享位写 `m_OutSource` 或 `m_InShared`；指针指向那个条目的把手，没有就当场做出来，所以内联的 `GetRealSource` 走到的整条链在块运行之前都在。运算还没有把手类（H8），运算的参数的 `m_Owner` 是 NULL。状态位不发布：IO 激活位和参数禁用位只经非内联的成员在状态库里读写，计划里说的“收回”就不需要了；代之以 `check_fields` 把把手的 `m_ObjectFlags` 和条目的程序位整个比，把手上出现的状态位就是差异（`ck_test` 里有这一例：状态库里置了禁用位而把手上没有，干净；把手上用内联的 `ModifyObjectFlags` 置了，报一处）。
  - 构建期的内联检查（`src/ck/inline_check.cmake`，CTest `ck_inline_check`；本机 MSVC（Ninja 和 Visual Studio 两种生成器）和 WSL 的 GCC、Clang 上跑过，三个带把手层的 CI 任务推送之后才看得到）：把十个块不内联地再编一遍，列出符号，出现五个内联写者或内联读状态位的成员（`CKBehaviorIO::IsActive`、`CKParameterIn::IsEnabled`、`CKObject::GetObjectFlags`、`CKBehaviorLink::GetFlags`）就失败；还要求一个块确实用到的内联成员（`GetRealSource`）出现，免得列符号的工具什么都没列出来。反证：一个调 `CKBehaviorIO::Activate` 和 `CKParameterIn::IsEnabled` 的临时文件，检查报出这两个。
  - 门（`tools/oracle-replay/real.cpp`）：原因有几条同时成立时，计 `Gate` 顺序里最前的一条（所有输入参数一起看，H4 留下的那条改了）。原因改成：执行函数不是原型的；输入参数、共享链或真来源在别的活着的根脚本走法里 / 不在任何走法里；真来源是运算输出；真来源或调用可能写的参数（输出、局部参数和它们的去向链）是不透明类型；读或写的参数类型没有登记；读或写的值不是它的定长类型的大小，或来源的值不是输入参数类型的大小（H4 的“来源大小”并进这一条）；块自己的规则。每个 `RealBlocks` 行有一个具名的规则函数（`RealBlock::ready`），写的是块的代码不检查就用的东西：不检查就解引用的参数（Switch On Parameter 的测试值、Test 的两个比较参数、Parameter Selector 的输出和每个输入对应的输入参数、Counter 的输出指针）、读值之前没有初始化的变量（Threshold 的三个输入、Sequencer 的输出）、拷值进去的变量的大小、Test 的运算符超出六项的表、Identity 输入输出个数不同时会抛异常、Streaming Event 每个输入一位。参数类型可变的块，大小按块的代码实际看的那个类型（实例的）来挡。
  - 真调用前后不再取两份整个镜像：取调用能改到的项（块自己、它的 IO 和参数、它可能写的参数在走法里的项）和它可能写的走法之外的参数，并把它碰得到的把手比一遍；`c` 行列的项必须是调用能改到的。改不到的项由记录末尾的整份镜像照旧覆盖。每次结构块写入和放手之后，全部把手重写一遍、比一遍。本机量过（秒数在报告里）：这一步的第一版每次真调用前后各取一份整个镜像、各比一遍全部把手，带把手层的重放比不带的慢好几倍，只去掉把手的检查还慢一倍多；改成上面的做法以后和不带把手层的构建差不多。H4 提交时的版本没有在同样的条件下量过。
  - 不相等时装回去的也包括调用写到走法之外的参数。
  - `real:` 行改用 `std::string` 拼；`RealKernel::name` 是原型的名字并判空；`GateTexts` 按枚举下标；`Summary::diff_real` 去掉（总数由各行算）；只剩测试在用的自由函数 `entry_of` 去掉。
  - 手写的 `tests/data/threshold.trace`（数值是编的）：Threshold 读图的三个局部参数，写自己的输出，输出传播到图的第四个局部参数；CTest `reck2_oracle_replay_threshold` 要求一次真调用、相同、改到一项别的条目的项、零差异。`tests/data/binary_switch.trace` 里 Boolean 的类型行改成派生自 Integer（手写时写错了，CK 的表里是 Integer）。
  - 完成标准（数字只在报告里）：两份本机轨迹上十个块过了门的真调用全部和记录相同，零差异；三遍对照零差异；每条类型行要么和 CK 自己的表相同（名字、默认大小、标志、`DerivedFrom`），要么不在表里、按名字列为插件登记的，没有不同的；`check_fields` 零不一致；和记录相同的真调用改到的别的条目的项数大于零，写到别的活着的根脚本走法里的参数也大于零，后者让那个根脚本后来的 `x` 行算作“已经在状态库里”，这是输出里除了 `real:`、`types:` 行以外唯一变了的一行；这样的写，凡是那个根脚本之后还开始过的，都由它的 `x` 行核实了，有一处那个根脚本之后再没有开始过，没有核实。不带把手层的构建在两份本机轨迹和手写轨迹上的输出和 H4 逐字节相同。反证（不进仓库）：去向的顺序倒过来，两份轨迹都没有差异（数据里分不出去向的顺序，顺序只由 `value_test` 检验，它在这个改法下失败）；每个输出丢掉最后一个去向，Identity 和 Parameter Selector 的真调用报出差异；字段规则不写输入参数的 `m_ParamType`，`check_fields` 和真调用都报出差异。
  - 没验证的：块自己的规则在两份数据里一次也没有挡下调用，规则函数只是照源码读出来的；`GetInputParameterValue` 等的错误返回（这十个块都不看返回值）；去向的顺序（见上）；类型可变、IO 或参数个数可变的块的实例和原型的对照（`reck2-proto-check` 在这些块上报出差异，规则是 H6 的事）；插件登记的类型（读写它们的调用挡在门外）；编辑之后 `Context::sync` 对把手的重写只由 `ck_test` 检验：两份轨迹里没有一处编辑改到活着的把手的字段（别的根脚本走法里的调用挡在门外，把手不跨根脚本），让 `sync` 什么也不做，两份轨迹的输出不变；运算的把手和运算的参数的 `m_Owner`（H8）；写到不在任何走法里的参数（轨迹不记，数据里这样的写是零）；Identity 抛异常、Counter 旧版本（函数不是原型的）这些路径。

### H6 从原型建实例

- 对象编号的分配器（创建这一半）。
- 原型描述补全：默认值、是不是设置项、函数和回调、回调掩码。原型在登记时就建好，不等第一次用（建原型的函数拿不到上下文，所以登记表可以填完就冻结；这一步扫一遍被调用的源文件确认它们确实不碰上下文）。一个块的原型函数必须在它的任何实例执行之前跑过：Calculator 和 Test 在原型函数里填自己的表。
- 按 CK 的创建顺序和它的几个怪处建实例：输入参数的默认值不写进去；设置项不带设置标志；类型没登记的输入和局部参数跳过。
- 完成：对两份轨迹里每个原型在编译名单里的函数块，新建的实例和轨迹里的实例相同；**例外只有两种：原型的行为标志允许 IO 或参数个数可变，或者它有编辑回调；除此之外的任何差异都算错。** 按原型列出结果。对象编号的顺序只有依据源码写的单元测试，列为“没有用数据验证”。
- 主会话 2026-12-20 对这条完成标准的裁定：
  - “例外”按列表算，不按整个原型算：只有原型的行为标志放开的那个列表可以个数不同、参数类型不同；块自己的字段和别的列表照比。这比原来写的严，接受。
  - 轨迹里的实例来自读文件和复制，不来自 `InitFromPrototype`。文件里存下来的样子和现在的原型不同（结果里列的两种：缺设置项的局部参数；多一个行为标志）不是建实例的错，依据是 `CKBehavior.cpp` 的 `Load`（行为标志取文件里的，`InitFctPtrFromPrototype` 再或上原型的；局部参数列表只在文件存了它时按文件装；新旧两种数据版本的分支主会话都读过）和 `Copy`（审计读的）。比对时不比的位只有结果里列的那几个，都是“怎么建的、放在哪”决定的，不是原型决定的：`DYNAMIC`、输入参数的共享位、IO 和参数上的 `NAMESHARED`、块上的 `TOPMOST`。工具打印的是整个标志字，所以“多一个行为标志”那一行看上去差两位，另一位是不比的 `TOPMOST`。这样的行**不加豁免规则**：`reck2-proto-check` 照旧把它们列为不同，在两份本机轨迹上以“不同”结束；每一行都要在报告里有依据。后面的步骤拿它的输出和主会话存的参考输出逐字节比，多一行少一行都要解释。
  - 另一个版本存下来的实例（没有编进来的原型能建它）只计数、不比。

- 结果（H6 实现时）：
  - 原型：建 `CKContext` 时（`reck2::ck::Context` 的构造函数）对每个 `RealBlocks` 行跑它的声明函数和原型函数，结果留在上下文里（`Context::prototypes()`），不等第一次用；重放的真核函数和 `reck2-proto-check` 都用这一份，不再各自声明。所以一个块的原型函数总在它的任何实例执行之前跑过。十个源文件的声明函数和原型函数逐个读过：只调 `CreateCKObjectDeclaration`、`CreateCKBehaviorPrototype` 和声明、原型自己的成员，Test 另外填它文件里的两张函数表，都不拿上下文、不碰上下文。块自己的表每建一个上下文就重填一次，填进去的内容相同。
  - 原型描述：默认值（文字或字节）、是不是设置项（`CKPARAMETER_DESC::Type`）、函数、回调、回调掩码，`CKBehaviorPrototype` 自己从 H3、H5 起就存着；程序这边的 `PrototypeDesc` 只放编辑要读的，没有加字段。回调掩码是原型的私有字段，头文件只让友元 `CKBehavior` 读，所以真的成员 `CKBehavior::InitFromPrototype` 读出来交给 `Context`，`Context` 按原型导入记下（`Context::callback_mask`，就是 CK 拷进 `BehaviorBlockData::m_CallbackMask` 的值）。只有在这个上下文里从它建过实例的导入有记录，从轨迹装进来的块没有：H7 分发回调要用掩码时再定它从哪里来。
  - 建实例：`Context::create_behavior` 照 `CKContext::CreateObject(CKCID_BEHAVIOR)` 给一个新的行为条目、下一个 `CK_ID`、对象表的一行和把手；`CKBehavior::InitFromPrototype`（`src/ck/behavior.cpp`）查过参数之后交给 `Context::init_from_prototype`，照 `CKBehavior.cpp` 的 `InitFromPrototype` 一步一步做：程序那一半用第一轮的 `program::init_from_prototype`（共享的名字、函数和回调、行为标志、兼容类，IO 和参数按 CK 的创建顺序追加）；版本取上下文里这个 GUID 的声明的版本，没有声明就是 `0x10000`；每个新对象按创建的顺序拿下一个 `CK_ID`、进对象表；`Store::sync`（新参数的初值是类型默认大小个 0 字节）和把手的字段规则；最后写输出参数和局部参数的默认值。CK 的几个怪处照做：输入参数的默认值不写；设置项建成普通的局部参数，不带 `CK_PARAMETEROUT_SETTINGS`；类型没登记的输入参数和局部参数不建（`CKContext::CreateCKParameterIn`、`CreateCKParameterLocal` 先查 `CheckParamTypeValidity`），输出参数照建，只是没有类型（GUID 读出来是 0）。
  - 对象编号的分配器（创建这一半）：`Vm::last_object_id`（`CKObjectManager::m_ObjectCount`），新对象拿下一个。还没有经 VM 销毁的对象，所以没有空闲编号表，也不重用编号。下一个编号在对象表里已经有行时（对象表从外面填过，比如重放）拒绝创建，什么也不改。
  - 默认值的文字经类型的字符串函数写进去（`CKParameter::SetStringValue`、`CKParameterLocal::SetStringValue` 移出了 `FatalStubs`）。`src/ck/types.cpp` 只给 Integer 和 Float 字符串函数（编进来的块的文字默认值只有这两种类型：Counter、Streaming Event、Switch On Parameter），照 `CKIntStringFunc`、`CKFloatStringFunc` 读文字的那一半；参考实现用的 `sscanf` 依赖区域设置，这里用 `std::from_chars`，前面照 `sscanf` 跳过空白和 `+`；十六进制的浮点数不读（只有编进来的块的默认值走这里）。CK 不管默认值写没写成；这里写不成，`InitFromPrototype` 就返回那个错误（已经建好的对象留着），免得实例悄悄和 CK 的不同。例外是类型没登记的输出参数：CK 的 `SetStringValue` 在它上面失败、结果被丢掉，所以文字默认值什么也不写，这里跳过；字节默认值照写（`CKParameter::SetValue` 不查类型）。
  - `reck2-proto-check` 改成拿新建的实例和轨迹里的实例比：每个编进来的原型建一个实例（`create_behavior` 加 `InitFromPrototype`），从模块里读回来，和每一条原型 GUID 相同、版本等于声明版本的 `B` 行比（按声明的版本挑行，不按建出来的实例的版本）。版本不同的行是这个块的别的版本存下来的，没有哪个编进来的原型建得出来，只计数、不比。比的是：块的名字、种类、版本（`InitFromPrototype` 给新实例的那个，所以版本给错了会在这个原型的每一条行上报差异）、行为标志（去掉 `TOPMOST`：块放进图里时清掉）、兼容类、`fn`、`cb`、`cbmask`、对象标志；五个列表各自的个数，列表里每项的名字、对象标志和参数的类型。对象标志去掉创建的路径和图决定的位：`DYNAMIC`（`CreateObject` 的选项，复制来的或动态加载的对象带着它）、输入参数的共享位（图里的 `ShareSourceWith`）、IO 和参数的 `NAMESHARED`（`InitFromPrototype` 给每一项共享名字；加载时 `CKBehavior::HierarchyPostLoad` 只给名字和原型不同的项换成共享的）。块自己的 `NAMESHARED` 两条路上都有，照比；设置项上的 `CK_PARAMETEROUT_SETTINGS` 也照比，所以“设置项不带设置标志”有了数据上的检验。不比的：`CK_ID`（轨迹里是加载的顺序）、所属对象、父图、目标参数、优先级、链接、来源、去向（都是图的），以及值。手写的 `tests/data/binary_switch.trace` 和 `threshold.trace` 里，块的对象标志改成带 `NAMESHARED`（手写时漏了；真实轨迹里块的名字都是共享的），两种构建的重放输出不变。
  - 计划里的例外按列表算，不按原型算：原型的行为标志放开了哪个列表（`VARIABLE*` 让编辑器改个数，`INTERNALLYCREATED*` 让块自己的代码增删或改类型），那个列表的个数和参数类型可以不同，超出新建实例个数的项不比；这样的实例算“放开的”，报告按差异的种类计数。块的字段和没放开的列表一律照比。名单里处理 `CKM_BEHAVIOREDITED` 的五个块（Identity、Parameter Selector、Streaming Event、Switch On Parameter、Test），回调改的列表都已经由行为标志放开，所以“有编辑回调”这一种例外没有写成代码，比计划的字面更严。
  - 完成标准（数字只在报告里）：两份本机轨迹上，没有放开任何列表的三个块（Binary Switch、Counter、Threshold）每一条声明版本的实例都相同；别的块只在放开的列表上有差异，只有两种文件里的残留不同：Switch On Parameter 有实例缺了设置项那个局部参数，Parameter Selector 有一个实例的行为标志多了 `CKBEHAVIOR_INTERNALLYCREATEDOUTPUTPARAMS`。两种都是文件里存下来的样子，不是建实例的错：`CKBehavior.cpp` 的 `Load` 先取文件里的行为标志，再经 `InitFctPtrFromGuid` 只或上原型的位，局部参数整个按文件的列表装，`HierarchyPostLoad` 只改名字，不补原型里有、文件里没有的参数；复制来的实例（这些行都带 `DYNAMIC`）由 `CKBehavior::Copy` 照搬源对象的行为标志和五个列表；同一个原型别的实例又都和新建的相同，一种确定的建法给不出两种样子。按计划的字面算错，留给主会话定。Counter 有别的版本的实例（就是 H5 里函数不是原型的那些），不比。反证（不进仓库）：给设置项加上设置标志，两份轨迹上 Switch On Parameter 的每一条实例都报出差异，`ck_test` 也失败。
  - 没验证的：`CK_ID` 的顺序（轨迹里的编号来自加载）、默认值（轨迹里的值是文件里的）、新参数只得到类型默认大小个 0 字节，CK 的 `CKParameter` 构造还跑类型的 `CreateDefaultFunction`（Matrix、参数类型枚举、结构体、2D 曲线、集合等；编进来的十个块没有这种类型的参数）、类型没登记的那几个怪处（编进来的块没有这样的参数），都只由 `ck_test` 依据源码检验；从轨迹装进来的块没有回调掩码的记录；字符串函数只有 Integer 和 Float 两种；`CreateInput`、`CreateOutput` 在行为是动态对象时把 `DYNAMIC` 传给新的 IO，这里没有做（建的块都不是动态的）；编号的重用和对象的销毁不做；CI 上的 `reck2-proto-check` 只走“相同”这条路（手写的两份轨迹）。

### H7 回调、换函数、加载期的状态

- H6 留给这一步的（审计的意见）：
  - 新对象的 `CK_ID` 从哪里开始：`Vm::last_object_id` 从 0 起，带着 `CK_ID` 装进来的对象不推它。在从轨迹装起来的 VM 里，回调里建对象会拿到 1、2……，那一行已被占时创建被拒绝，后来的结构块还可能带来同一个编号。回调要建对象的块真跑之前，先定下这个 VM 里创建从哪里开始，定不下来就把这样的块留在回放上。
  - 回调掩码：`Context::callback_mask` 只有在这个上下文里从原型建过块的导入才有；从轨迹装进来的块没有。分发从哪里取掩码在这一步定（程序里它由“绑定”推出，见 `graph-bytecode.md` §2）。
  - 新参数的初值现在是类型默认大小个 0 字节，CK 还跑类型的 `CreateDefaultFunction`（Matrix 是单位阵等）；字符串函数只有 Integer 和 Float；`CKContext::CreateObject` 本身还在 `FatalStubs`，只有 `Context::create_behavior`。回调里用到哪个就补哪个，没用到的不补。
  - 谁改了模块，谁在改完之后调 `Context::sync`（和 `Store::sync` 一样）。两份轨迹里没有一处编辑改到活着的把手的字段，所以回调里的编辑（加减 IO、改参数类型）是它第一次被数据检验：这一步的报告要数出来。
- 回调的分发（消息到掩码位的表）；`SetFunction` / `GetFunction`。
- 重放里的顺序，写成规则：
  1. 装结构，建状态；
  2. 装一遍图状态（Interpolator 的加载回调要读一个设置项的值来挑变体，所以回调之前状态必须在）；
  3. 给真块发加载消息；
  4. 再装一遍图状态，但跳过真块自己拥有、轨迹又不记内容的那些项（回调会改写局部参数，要恢复成记录里的值；块自己的堆结构不能被盖掉）。
  - 之后每次整份重装图状态，同样跳过那些项。
  - 一个根在块建了自己的堆状态之后被重写：这个块退回回放（Calculator 只在缓存的表达式和输入不同时才重新解析，状态被恢复之后它不会重建那棵树）。
- 哪个变体在跑，由 reCK2 自己跑加载回调来决定；轨迹只记“函数是不是原型的那个”，不记是哪一个（导出轨迹的程序是静态链接的，看函数在哪个模块里分不出来）。选错了会表现为这个原型的不相等。
- 完成：每个实例“函数是不是原型的那个”的预测和结构行相同（已知由宿主替换的 Random 除外）；回调之后结构仍然通过第一遍对照；Calculator、Counter 的旧版本、Interpolator 的各个变体零差异（要 VxMath 的变体链接真的 VxMath）。

- 结果（H7 实现时）：
  - 名单加了 Calculator 和 Interpolator（`Calculator.cpp`、`Interpolator.cpp` 和它用的 `hsv_rgb.cpp`，不改地编进来），`RealBlocks` 十二行。行里可以列块会跑的函数并给它们起名（Counter 两个，Interpolator 九个，每个都按行的规则读过；一个函数可以再带自己的规则，`NamedFunction::ready`，门按块现在装着的那个函数查）：列了的只跑列的，没列的只跑原型的函数，所以 Sequencer 和 Streaming Event 的旧函数（它们的加载回调按版本换上）照旧不真跑；报告按函数名计数。行上还有“有自己的状态”一项，只有 Calculator 标着。VxMath 不用加源文件：链接只多要了 `CKParameter::SetGUID`（Calculator 的编辑回调里调，这一轮不发编辑消息，进 `FatalStubs`）。Calculator 的规则：表达式和局部参数 0 是带结尾的字符串、局部参数 1 是一个 `Node_Total_Struct` 的大小、表达式转大写（只转 ASCII，照 `CKStrupr`）、去掉空白（C 区域设置里 `isspace` 的那六个字符，照 `remove_space`）之后不超过 128 个字符（解析用的全局数组 `node_stack`、`op_stack`、`token` 各 256 项：开头的负号先推一个零节点、排空运算栈时再推一个运算节点，所以一个字符至多两个节点、一个运算）、表达式里单独的字母都有对应的输入参数、表达式之后的每个输入参数都有不超过 `float[3]` 的值、输出 0 不超过 `float[3]`（`SetOutputParameterValue` 按输出自己的长度从那个 `float[3]` 拷）；Interpolator 行的规则：参数都在、至少三个输入参数、有输出、Value 是一个 `float`；它的九个函数各自的规则：A 和 B 的值正好是这个函数的变量的大小、输出 0 不超过它（按块装着的函数查，不按输出现在的类型：回调只在加载、编辑时按输出类型挑函数，重写后放回的函数或改过类型的输出可能和它不配；审计的反证让 `InterpolatorVector` 的块跑 `Interpolator2DVector`，原来的规则放行，现在挡在块的规则上）；Counter 的规则改成输出正好一个 `int`（旧函数用 `GetOutputParameterValue` 读它）。
  - 把手层：`CKBehavior` 的 `SetFunction`、`GetFunction`、`GetVersion`、`CallCallbackFunction`、`InitFctPtrFromGuid`（它里面 `InitFctPtrFromPrototype` 的那一步；单独的成员没有调用者，没写）、`GetInputParameterReadDataPtr`、`GetLocalParameterReadDataPtr`，`CKParameter::GetGUID`，`CKParameterIn::SetType` / `SetGUID`，`CKContext::OutputToConsole`，`CKStrupr`。块的函数在程序里还是 `program::Kernel`：原型的函数由原型导入命名，别的函数第一次被 `SetFunction` 时从 VM 的计数器（新加的 `Vm::last_host`，重放的宿主编号也从这里取，两边不会重）拿一个宿主编号并登记核函数；`Context::function_of` 把两种都换回 CK 的函数，`GetFunction` 就是它。回调的掩码和参数跟着绑定走：`InitFromPrototype`、`InitFctPtrFromGuid` 读原型的私有字段（只有 `CKBehavior` 读得到），`Context` 按导入记下；`CallCallbackFunction` 照 `CKBehavior.cpp` 的消息到掩码位的表，用块的绑定查掩码，没在这个上下文里绑定过的块没有掩码，收不到消息（这回答了 H6 留下的“掩码从哪里来”）。字段规则：改了把手字段的成员（`CKParameterIn::SetType`）返回之前 `sync`，因为块可能紧接着内联地读它；不改把手字段的（`SetFunction`、`InitFctPtrFromGuid`）不 `sync`。`CKParameterIn::SetType` 带 `UpdateSource` 时，走法抽成 `program::type_walk`，来源局部参数的类型和值照 `CKParameter::SetType` 的规则（新的 `state::set_param_in_type`），`edits.hpp` 和规格 §8.1 里这条缺口去掉了。字符串函数加了 Boolean（Interpolator 的设置项默认值 `"FALSE"`，`CKBoolStringFunc` 的读那一半）。
  - 重放（`oracle-trace.md` §8“加载”）：结构块装好、第 0 遍都过了之后，结构里第一次出现的、原型编进来了的函数块按结构里的顺序 `InitFctPtrFromGuid`、收到 `CKM_BEHAVIORLOAD`；`sync` 之后再读回结构、核对走法，镜像再装一遍。块按 GUID 找真核函数（CK 绑定不看版本），所以 Counter 的旧版本现在是 Counter 的调用；门的第一条原因从“函数不是原型的”改成“函数不是行允许跑的”，新加“自己的状态丢了”。加载之后还核对结构里每个行为除了函数、回调和绑定之外没有变，别的根脚本的镜像也没有变（这一步移到了加载之后，Streaming Event 的加载回调写输出、会传播）。标着“有自己的状态”的块（Calculator）有轨迹只记长度的状态：它的不透明局部参数永远不从记录装进去，从记录装进它任何一个局部参数的值和状态库里的不同时，它的状态就算丢了，以后的调用走回放核函数；根脚本重写时照计划同样算丢。CK 只加载一个块一次，重写时结构块会把函数、回调、绑定写回行里的样子，所以加载留下的那份要放回去。真调用之后比改动时按文件的写法比（不透明的项只看长度：Calculator 改了它树的指针，长度不变）。两份手写的轨迹（数值是编的，`check_trace.py` 自检通过）：`tests/data/counter_v1.trace` 是版本 1.0 的 Counter（`fn=host`），CTest `reck2_oracle_replay_counter_v1` 要求加载、预测、真跑旧函数都对上；`tests/data/calculator.trace` 有两个根脚本：第一个的 Calculator 加载后解析表达式并求值；接着一条不能对照的记录（嵌套的 `in=`）改了它的一个输入，所以下一条记录整份重装，重装不能盖掉 `Buffer` 里的树，它的第二次调用不再解析、用留下的树算出新值；第二个根脚本的第一份镜像里局部参数 0 已经是表达式（和加载回调写的 `#####` 不同），所以它的状态算丢了，调用走回放。CTest `reck2_oracle_replay_calculator` 要求三次调用两次真跑、相同，一次挡在“自己的状态丢了”，两个块有自己的状态、一个丢了。它检验了：只比长度和不透明门的例外、自己的不透明项永远不从记录装进去、从记录装进来的值不同就丢状态、加载消息真的到了 Calculator（审计时这三条用这份轨迹反证不出来；改了之后不发加载消息、把不透明的项照记录装成零、从不丢状态，各自都报出一处差异）。
  - 完成标准（数字只在报告里）：两份本机轨迹上，编进来的原型的每一个块都加载了，绑定没有失败；结构块里这些块的每一行，加载之后的 `fn=` 和行相同，`cb=`、`cbmask=` 也相同，零不同（Random 不是编进来的原型，不在其内）；每个结构块（包括重写）在加载之后仍然读回、走法不变，第 0 遍全部通过；Calculator、Counter 的旧函数、Interpolator 跑到的两个变体（`InterpolatorColor`、`InterpolatorVector`，“Euler Angles”输出也是后者）真调用零差异，三遍对照零差异；回调改掉的参数类型是零（每个 Interpolator 的输入在文件里已经是输出的类型）。不带把手层的构建在两份本机轨迹和三份旧的手写轨迹上的输出和 H6 逐字节相同。反证（不进仓库）：不发加载消息，Interpolator 和旧 Counter 的每一行都报出“函数是 proto、行是 host”，它们的调用都挡在“函数不是行允许跑的”（function not listed）；让宿主编号指向别的宿主函数，旧 Counter 和 Interpolator 的真调用报出差异。
  - `reck2-proto-check`：新的两行原型。Calculator 没有新的不同；Interpolator 的每一行都只在 `fn` 上不同（文件里 `host`，新建的实例 `proto`）：新建的实例没有经过加载，输出还是 Float；文件里的实例输出是被放开的那个列表改过的类型，加载回调按它换了函数。重放的加载核对对每一行都比了 `fn`（相同），所以这里不加豁免，输出里多出的行就是这一种（工具只列前 20 条，原来的几条已知的不同被挤出了列表，按原型的计数看：别的原型的计数和 H6 相同），留给主会话定要不要让这个工具对有加载回调的原型不比 `fn`。
  - 没验证的：Interpolator 的 Float、2D 向量、整数、HSV 颜色、矩阵、四元数、矩形七个变体在数据里没有一次调用（只有 2D 向量有实例），只由来源和 `ck_test` 里的一例（输出改成向量后加载，得到 `InterpolatorVector`、A 和 B 改成向量、把手马上看到）看过；回调改参数类型在数据里一次也没发生（`SetGUID(…, TRUE)` 改来源局部参数只由 `state_test` 检验），所以编辑之后 `Context::sync` 对活着的把手的重写仍然没有被数据检验；Calculator 的“丢了状态”在数据里只走到一条路（唯一一次挡在“来源是运算输出”的调用，回放核函数的 `c` 行改了它的局部参数 0，它之后没有调用），根脚本重写和真调用之后装回那两条路没走到（“从记录装进来的值不同”由手写轨迹检验）；两份本机轨迹检验不到的：自己的不透明项永远不从记录装进去这一条（审计把它们照记录装成零，两份轨迹的输出不变，只有手写轨迹报出差异）；Calculator 的两条新界限（128 个字符、输出不超过 `float[3]`）一次也没挡；Interpolator 按函数的规则只在反证里挡过；回调改参数类型时新值不跑类型的 `CreateDefaultFunction`（Matrix 的单位阵、Quaternion 等，现在是零字节），Interpolator 的回调能走到这里，数据里没有一次改类型；复制来的块（`DYNAMIC`）在 CK 里不收加载消息，这里也发（数据里预测照样全对）；编辑、删除等别的回调消息不发（轨迹里没有）；加载回调之间的顺序；Calculator 的乘方按版本改全进程的表（`KnownExceptions`，数据里都是 2.0）；Calculator 在块释放时不收到删除消息，它解析出来的树不释放；回调里建对象（编进来的加载回调都不建，`CKContext::CreateObject` 和 CK_ID 的起点照旧没定）。
  - 主会话的裁定（2026-12-20，主会话自己重建、重放过，输出和复审的逐字节相同）：`reck2-proto-check` 对“行里列了可换函数”的原型不比 `fn`，计进“不比：`fn`（由加载回调决定）”：重放的加载核对对结构里每一行都比了 `fn`，那是更强的检查；这里再比只会把文件残留的那几条已知的不同挤出列表。这个改动交给下一步顺手做（见 H9 的“H8 留给这一步的”）。审计留下的整理项（`set_param_in_type` 的三步改类型、`kernel_for` 里马上被重放盖掉的宿主登记、走不到的 `0x10000u` 分支、`call_real` 里每次调用建的名字查找）等那些文件下次被改时一起做，不单独立步。现在的参考输出是 `reck2-data/h8/main-*.out`。

### H8 参数运算

- 前一半（不要运算库）：
  - 运算的函数在加载时绑定一次（现在是每次求值查表）；
  - `CKParameterOperation` 的把手，两个输入和输出是真指针；登记表存原始的 CK 运算函数指针；
  - 回放用的运算函数：轨迹里出现过的每种运算一个，返回记录里那个输出的值。这样不需要运算库也能检查“什么时候去取”：真块调用期间落在运算输出上的每一处改动，都要能由这个块做的一次取值解释。
  - 在真的运算函数能跑之前，输入由运算喂的调用一律被 `real_gate` 挡下。
- 类类型（H5 留下的；“类型没登记”是现在调用留在回放上的最大原因）：轨迹里有、CK 自己的表里没有的类型行里，按名字看有一部分是渲染引擎的类的参数类型（3D Entity、Texture、3D Object、Material 等）。**没核实的推断**：CK2 自己的类在各自的 `Register` 里用 `CKPARAMETERFROMCLASS` 登记参数类型（主会话在固定提交的源码里看到这个宏用在 `CKObject`、`CKSceneObject`、`CKBeObject`、`CKBehavior`、`CKGroup`、`CKScene`、`CKLevel` 等上），渲染引擎的类很可能走同一个宏，但它的源码不在四份输入里，没有人读过。GUID 在不在 CK2 的头文件里不能当判据（Keyboard Key 的 GUID 也在 `CKEnums.h` 里，它却不是类的类型）。这一步先核实，再做，规则是：一行登记只能由头文件（类的编号、父类、GUID）和这个宏的展开写出来；轨迹的类型行只用来对照，不用来填；逐字段对上才登记，要靠轨迹才写得出来的行照旧不登记、按名字列出。值是对象的 `CK_ID`，状态库照字节存。放开之后，块自己的规则（`RealBlocks` 行里的规则函数）第一次真的要挡东西：凡是要拿对象本身而不只是编号的调用由它挡下。这些规则到现在一次也没挡过、也没有进仓库的测试，所以完成标准是：这些类型不再出现在“类型没登记”的原因里；新放开的真调用零差异，按块列出；每条块规则挡下的次数进报告；做一次反证（去掉一条会被触发的块规则，必须报出差异；一条都不触发就照实写“规则仍然没有被数据检验”）。真正由插件登记的类型（Font Type、Keyboard Key 等）不在这里，等它们的登记代码能编进来。
- 后一半：把标准运算库（Ballanced 用的那一份，Apache-2.0；轨迹那次构建用的就是它）不改地编进来，链接真的 VxMath。然后 Op、Mini Calculator 和由运算喂的输入真跑。运算库的入口是 `CKParamOpInitializeOperationTypes` 和 `CKParamOpInitializeOperationFunctions`（各收一个 `CKContext*`；180 次类型登记、422 次函数登记）。用 C 运行库随机数的六处运算保持回放（没有固定种子）。
- 完成：前一半零处解释不了的改动；后一半零差异，或者按原型列出。

- 结果（H8 实现时）：
  - 类类型：先核实。渲染引擎的源码不在四份输入里；实验树里有 Ballanced 的 `RenderEngine`（Apache-2.0），只拿来核对，不编、不拷（不是固定提交的输入，提交号在报告里）：它的 25 个类在各自的 `Register` 里用同一个宏 `CKPARAMETERFROMCLASS` 登记参数类型，用的 GUID 都是 `CKEnums.h` 里的 `CKPGUID_*`，父类和 `CKDefines.h` 的类编号、程序里的类层次一致；类型名是各类的 `GetClassName`（“2dEntity”“SpriteText”这种名字只能从那里来，头文件没有）。照计划的规则（逐字段对上才登记）只登记两份轨迹里有类型行、而且逐字段相同的 12 个类，加上它们的 `DerivedFrom` 指到的两个祖先（`Render Object`、`Sprite`：没有自己的类型行，只经子类的 `derived=` 对上，不登记的话派生链在那里断开）。别的 9 个类（`Kinematic Chain`、`Place`、`Target Camera` 等，数据里没有）和两个重复 GUID、会被 `RegisterParameterType` 拒绝的类（`Grid`、`Keyed Animation`）不登记，所以从第一个没登记的渲染引擎类起，类型下标和 CK 的不同（编进来的块只拿下标比相等）。要不要把这 9 个也登记上（行同样只由头文件、宏和类名写出来，只是没有数据对照），留给主会话问用户。`src/ck/types.cpp` 的类表按 CK 那个循环的类编号顺序排，`DerivedFrom` 照旧由类层次推出来。插件登记的类型（Font Type、Keyboard Key 等）照旧不登记。
  - 运算函数在加载时绑定一次：类型登记表给每个登记的函数一个编号（同一组类型再登记时旧函数留在原编号上，和 CK 里运算记下的指针一样）；绑定（函数编号和“对调”）是状态库里运算条目的状态（`state::OperationState`，不进镜像），`Values::bind` 照 `CKParameterOperation::Update` 查一次，`evaluate` 只用记下的。规格 §2、§8.1、§8.3、§9 跟着改。
  - `CKParameterOperation` 的把手：`m_In1`、`m_In2`、`m_Out`、`m_Owner`、`m_OperationGuid` 进字段规则，运算的参数的 `m_Owner` 是运算的把手（H5 里是 NULL），`check_fields` 也比这些。`m_OperationFunction` 不进：绑定是值模块的状态，没有内联的读者。
  - 计划这一段自相矛盾（“输入由运算喂的调用一律挡下”和“真块调用期间落在运算输出上的改动要由一次取值解释”不能同时成立：都挡下了就没有可解释的改动）。按能检验的那种读法做：由运算喂的调用照常真跑，运算绑定在回放运算函数上（它带更新地读自己的两个输入，再把这次调用的 `c` 行给它的输出的值写进去），落在运算输出上的 `c` 行由调用之后的状态核对：等于记录的叫“解释了”，不等的叫“解释不了”并算差异。门的“真来源是运算的输出”这一条改成“运算的规则”（见下）。这一点请主会话确认。
  - 后一半：标准运算库的两个源文件不改地编进来，建 `CKContext` 时调它的两个入口；`CKParameterManager` 的 `RegisterOperationType`、`RegisterOperationFunction`、`GetOperationFunction` 是真的（运算类型记在上下文里，函数进 VM 的类型登记表，CK 的函数指针按编号另记；`GetOperationFunction` 用的就是值模块绑定用的那次查找）。VxMath 不用加源文件。运算库链接要的世界对象的成员（对象、场景、组、数组、声音、曲线、纹理、时间和渲染管理器，以及 `CKParameter::GetOwner`、`CKContext::OutputToConsoleEx`）进 `FatalStubs`。`RealOperations`（`src/ck/blocks.cpp`）列可以真跑的运算函数，每个按源码读过、带一个具名的规则函数：浮点和整数的加减乘、浮点除（除数不为 0：除以 0 走 `HandleDivByZeroFloat`，那里碰世界）、整数取模、整数转浮点、向量取 Y、包围盒取 Min、两个浮点拼成 2D 向量、字符串长度、字符串相加，一共 13 个，每个在两份数据里都真跑过。从字符串设值（`CKGenericSetString`）不列：两份数据里绑定到它的调用全部经 Op 来，结果都是对象类型（数组、纹理、声音、3D Entity、组、脚本；CK 的 `CKObjectStringFunc` 按名字找对象），一次也不会真跑，列上就是没有调用者的代码。规则在调用之前读状态库：由运算喂的输入在那时还是运算上一次求值的值。会因新值出错的地方（除数为 0 会碰世界）规则不收由运算喂的输入；别的（Test 和 Mini Calculator 的运算符、字符串的结尾）调用读到的是 CK 自己的值（记录里的，或名单里的运算函数算的），没有覆盖，写在 `RealBlock::ready` 的注释里。别的函数——碰世界的和用 C 运行库随机数的——在重放里改绑到回放运算函数上；绑定不到函数的运算照旧（`DoOperation` 拷输入 1，值模块照做）。
  - 新块：Op（`DoOp.cpp`）和 Mini Calculator，`RealBlocks` 十四行。Op 的加载回调向参数管理器要函数指针、存进它的 `Buffer` 局部参数，所以 Op 标着“有自己的状态”；它的规则要求那个指针是 `RealOperations` 列的函数、并且那个函数的规则在 Op 的参数上成立。Op 的回调另外两条路（编辑消息；只有两个局部参数的旧实例，会建第三个）进 `FatalStubs`，两份轨迹里 Op 的实例都是三个局部参数。内联检查也编运算库，仍然没有禁用的内联成员。
  - 手写的 `tests/data/operation.trace`（数值是编的，`check_trace.py` 自检通过）：一个根脚本里 Identity 的输入来自一个加法运算（真的运算函数），一个根脚本里 Op 做乘法，一个根脚本里 Identity 的输入来自一个随机运算（用 C 运行库随机数，绑定到回放运算函数）；CTest `reck2_oracle_replay_operation`。`value_test` 的运算用例改成先绑定，并加了一条“之后登记的函数要到下一次绑定才用上”。
  - 完成标准（数字只在报告里）：不带把手层的构建在两份本机轨迹和旧的手写轨迹上的输出和 H6 / H7 逐字节相同；带把手层的构建三遍对照零差异，只有 `real:`、`ops:`、`load:`、`types:` 行变了：这些类的类型不再出现在“类型没登记”里，新放开的真调用零差异；前一半（全部回放）和后一半解释不了的改动都是零；Op、Mini Calculator 和由运算喂的调用零差异；块规则挡下的次数按块列在 `real:` 行里，只有 Op 的规则挡过：它的函数不在名单里，碰世界的、用随机数的，还有从字符串设值到对象类型（按名字找对象）的那些；运算的规则一次也没挡。按计划给类类型定的反证（去掉一条会被触发的块规则，必须报出差异）由审核做了（不进仓库，那时名单里还有从字符串设值，规则只收 Integer 和 Boolean 的结果）：放开结果类型的限制（文本检查留着），这些 Op 调用真跑，大部分和记录不同，两份轨迹都报出差异，没有终止。别的反证（不进仓库）：不带更新地读（运算不求值），每次由运算喂的真调用都报出解释不了的改动；运算函数调用时把两个输入对调，由真运算函数喂的调用报出差异；Op 拿到加法而不是减法，Op 的减法调用报出差异；去掉 Op 规则里“函数在名单里”这一条，重放在 `FatalStubs` 里终止（碰世界的运算真跑了；这是终止，不是报出的差异）。H5 留下的去向顺序的反证按主会话的裁定在这里重做了一次（真块写到的输出现在多得多）：倒过来以后两份轨迹仍然零差异，去向的顺序仍然没有用数据验证，只由 `value_test` 检验（它在这个改法下失败）。
  - 没验证的：`RealOperations` 是按两份数据里绑定到的函数挑的；每个函数真跑了几次输出里没有单独列（Op 的调用按块计，`real:` 行里 Op 的“块的规则”把“函数不在名单里”和“名单里的函数的规则不成立”合在一起数），审核临时加的计数里 13 个都真跑过；运算的规则一次也没挡；新放开的类类型调用上，Op 的“函数在名单里”之外的块规则一次也没触发，没有被数据检验；回放运算函数只看得出少取了一次值，多取一次而值没有变的看不出；绑定不到函数的运算照旧绑定到没有函数（`DoOperation` 拷输入 1），这只在 CK 也查不到时和 CK 相同，而 `Grids.cpp`、`MidiBehaviors.cpp` 也登记运算函数，这个构建没有登记的参数类型报 0 GUID，所以这里可能查不到 CK 查得到的函数（两份数据里绑定到没有函数的是零；猜错了会是调用的差异，不会悄悄通过）；运算库的全局临时量（`KnownExceptions`）只在输入没接时读，名单里的函数的规则不让它们读；回放运算函数在一次调用里多次求值时只给最后的值；根脚本被重写时 Op 照 H7 的规则丢掉自己的状态（Op 的状态其实只由局部参数和类型决定，可以更宽，这里保守）；把手层在 Linux 上只编译和跑手写材料。
  - 主会话的裁定（2026-12-20）：（一）前一半的读法确认：由运算喂的调用照常真跑，运算绑定到回放函数，解释不了的改动算差异；计划原文那句“一律挡下”作废。（二）没有数据的那 9 个渲染引擎类也登记，放到 H9：不登记的话从第一个缺的类起类型下标和 CK 的不同，而下标经 `ParameterGuidToType` 是接口看得见的；行照旧只由头文件、宏和类名写出来。H9 反正要改导出器，给类型行加上下标，重新导出之后每个下标都能和数据对照；对不上的行撤掉并列出。（三）Op 在根脚本被重写时丢状态（第 6 关有两千多次调用因此留在回放上）先不放宽：要先核实它的状态确实只由局部参数和类型决定，放到 H9 的清单里，核实不了就保持现状。（四）`copy()` 复制运算之后要调 `Values::bind`（CK 的 `Update` 在 `RemapDependencies` 和不带文件的 `Load` 里也跑）：规格 §2、§8.3 和 `bind_operations` 的注释在第一个用 `copy()` 的步骤里补上。

### H9 块一级的补充导出，以及用它的块（要动实验树；用户 2026-12-19 同意）

- H8 留给这一步的（主会话 2026-12-20 的裁定）：
  - 导出器的类型行加一个下标字段（`ParameterGuidToType` 的返回值）；重放拿它和自己登记表里的下标比，计数进 `types:` 行。
  - 把没有数据的 9 个渲染引擎类（Kinematic Chain、Place、Target Camera、Curve Point、3D Sprite、Target Light、Character、BodyPart、Patch Mesh）按 CK 那个循环的顺序登记上，行只由头文件、宏和类名写出来；新轨迹上 CK 自己的类型和这些类的下标必须全部相同，不同的行撤掉并在报告里列出。两个重复 GUID 的类（Grid、Keyed Animation）照 CK 的 `RegisterParameterType` 处理：先读源码确认被拒绝的登记占不占下标。
  - `reck2-proto-check` 对行里列了可换函数的原型不比 `fn`（H7 的裁定）；改完之后它在两份轨迹上列出的不同应当回到文件残留的那几条，和 `reck2-data/h6/main-proto-*.out` 的那几行对照。
  - Op 的“根脚本被重写就丢状态”能不能放宽：先读 `DoOp.cpp` 确认它的状态只由局部参数和类型决定；是的话重写之后重新发一次加载消息来重建，否则保持现状。
  - 复审留下的两处文字：`context.cpp` 里 `write_fields` 上面的注释重排；`CKParameterOperation::Update` 的另外两个调用者写进规格。

- 实验树只经那个可重复执行的补丁脚本改，和第一轮一样；改完重新跑同样的两关。先查一件事：导出器能不能加在干净的固定提交上（不带实验树里那些关着的实验代码）。能的话从干净的构建导出，“轨迹等于干净参考实现的行为”这个前提就不再需要；不能就照旧，前提仍列为没核实。重新导出时两关用同一组宿主开关：现有的 L6 轨迹是开着粒子的“灯光更新”导出的，第 1 关是关着的。
- 导出器加三样（都不需要新的挂接点）：每次执行的帧时间；来源不在正在执行的根脚本走法里的输入在调用时的值（不在任何走法里的，和在别的活着的根脚本走法里的，两种都记：H4 的门挡下的正是这两种）；所有者上一帧收到的消息类型。格式文档和自检脚本跟着改，旧格式仍然能读。两份轨迹重新导出。
- 时间：`CKTimeManager::GetTime` 在头文件里内联地读墙上时钟（经 VxMath 的计时器，没有 VM 参数）。reCK2 自己的计时器在任何用时间的块真跑之前先定下来：时间由 VM 给，不读墙上时钟。
- 然后真跑：只依赖帧时间的块（Delayer、Timer、Per Second、Linear Progression），之前因为来源在外面被挡下的调用，以及按记录的输入跑的 Switch On Message。
- 完成：新文件上三遍对照零差异；每种新记录的数目进报告；这些块零差异；前面各步的结果在新文件上不变。

- 结果（H9 实现时）：
  - 导出器（`tools/oracle/CKDiagOracle.cpp`，仍然只在原来的五个钩子里）加了：类型行的 `index`（`ParameterGuidToType`）；执行记录行的 `dt=`（开始时共用的 `CKBehaviorContext::DeltaTime` 的字节，块读的就是它，不取 `Execute` 的参数：L6 里宿主自己执行的根脚本看到的是行为管理器上一次写的值）；`call` 行之后的 `dt`（调用开始时的帧时间和记录的不同时）、`s`（调用够得着、走法之外的每个对象在调用开始时的值：输入参数、共享链、真来源，真来源是运算输出时再走运算的两个输入）、`msg`（带 `CKBEHAVIOR_MESSAGERECEIVER` 的块的所有者上一帧收到的消息类型）；`X` 行的参数带 `type`；`stats` 多三项。格式号仍是 1，旧文件照样能读。格式写在 [`../spec/oracle-trace.md`](../spec/oracle-trace.md) §1、§3、§4、§5、§6、§8，`check_trace.py` 跟着改（新行只跟在 `call` 后面，`s` 行的对象不在这个根脚本的结构里，三项新计数和 `stats` 相同）。
  - 宿主开关：`apply_oracle_trace.py` 给 `physics_world.cpp` 加了 `BMMO_PARTICLE_LIGHT`（为 `0` 时不打开粒子的“灯光更新”），`run_trace.ps1` 总是设成 `0`，文件头的 `env` 行记着它，两关都是完整更新。补丁脚本连跑两次，第二次全是 `unchanged`。
  - 干净的固定提交上能不能加导出器：不能不动实验树就做到。导出的宿主（无头引擎）调实验代码的接口（`SetBehaviorPlanMode`、`m_NativeMode` 等），导出器自己也读这两个开关，补丁的锚点在实验树的 CK2 里；换成干净的 CK2 就要改实验树的子模块，这是不允许的（实验树的改动都属于别的实验）。所以照旧，“轨迹等于干净参考实现的行为”这个前提仍然没有核实。
  - 两关重新导出（本机 `reck2-data` 下的新文件夹；旧文件不动），都过 `check_trace.py`。
  - 时间：解释器早有帧时间（`Interpreter::set_delta_time`）；重放每条记录之前设成 `dt=`，把手层每次块调用之前写进 `m_BehaviorContext.DeltaTime`（`Context::kernel`），不读时钟。`CKTimeManager::GetTime` 等内联读时钟的成员没有块用到（上下文里没有时间管理器，`GetTimeManager` 照旧在 `FatalStubs`）。
  - 新块（`RealBlocks` 十九行）：Delayer（`TimerMini.cpp`）、Timer（`TimeTimer.cpp`，加载回调在 `TimeTimer` / `TimeTimerOld` 之间挑）、Per Second、Linear Progression（加载回调在三个函数之间挑，并给输入 0 和输出 0 改名、改类型）、Switch On Message，每行一个具名规则函数。行上新加 `needs`（`blocks.hpp`）：读帧时间（四个时间块）、读所有者上一帧的消息（Switch On Message）；和“有自己的状态”并列的 `state_from_load`：那份状态由加载回调从局部参数和类型算出（Op）。为它们真做的成员：`CKBehavior::GetOwner`（所有者的世界对象，`Context::world_object`：没有条目的 `CKBeObject`，只有上一帧的消息和等消息的计数）、`CKBeObject` 的构造和块与重放用到的消息成员（`IsWaitingForMessages` 没有调用者，不做）、`CKMessage` 的构造和引用计数、`CKObject::SetName`（新的 `program::set_name`）、`CKParameter::SetType` / `SetGUID`（`state::set_param_type`），字符串函数加了 Time 和 Percentage（照 `CKTimeStringFunc`、`CKPercentageStringFunc` 读文字的那一半，`sscanf` 的规则自己写，不依赖区域设置；把手层自己的浮点在 GCC、Clang 上也不融合乘加，`-ffp-contract=off`）。Switch On Message 的规则要求所有者是世界对象（对象表里没有它的 `CK_ID`，否则 `GetOwner` 给 NULL，块不检查就用）。只在编辑回调里用到的 `CreateInputParameter(CKGUID)`、`DestroyObject(CKObject*)` 和旧版本才走到的 `SetVersion` 进 `FatalStubs`。内联检查自动包括新块，仍然通过。
  - 门：原因多两条（“没有帧时间”“没有消息”，排在“自己的状态丢了”之后）。`s` 行的值在门之前装进调用够得着、走法之外的参数（类型不透明的和运算的输出除外；在别的活着的根脚本走法里的输入、输出、局部参数，不在任何走法里的只有输出和局部参数），状态库拒绝的值算读取问题；被门挡下的调用之后全部放回原来的值，真跑的调用之后放回它不会写的那些（理由在 `oracle-trace.md` §8）。H4 起挡在“来源在走法之外”的调用由此放开。
  - H8 留下的：类型行的下标和登记表比，计数在 `types:` 行；没有数据的九个渲染引擎类按 CK 那个循环的类编号顺序登记了（Grid、Keyed Animation 照 `CKParameterManager::RegisterParameterType`：GUID 已登记时在占位之前就返回，不占下标）；`reck2-proto-check` 对行里列了可换函数的原型不比 `fn`，计进“not compared: fn”；Op 的状态读 `DoOp.cpp` 确认只由局部参数 1、2 和参数的类型决定（三个局部参数的实例），根脚本被重写之后重新发一次加载消息重建，不再丢；`context.cpp` 的注释重排了；规格 §2、§8.3 写上了 `Update` 的另外两个调用者（不带文件的 `Load`、`RemapDependencies`）。
  - 完成标准（数字只在报告里）：新文件上两种构建三遍对照零差异；不带把手层的构建在旧的两份轨迹和六份手写轨迹上的输出和 H8 的参考逐字节相同；带把手层的构建在旧文件上除了 `real:`、`load:`、`types:` 行和新的计数，别的不变（旧文件没有帧时间和消息，新块挡在新原因上）；新文件上四个时间块和 Switch On Message 的真调用全部和记录相同，以前的十四个块也全部相同；类型下标全部相同。数据钉住的是九个类在每个空当里的个数（空当两边是数据里有的类型：CK 自己的类型和登记表末尾的两个枚举），以及只有一个位置的三个空当（Place、BodyPart、Patch Mesh）；Target Camera、Curve Point、3D Sprite 之间和 Target Light、Character 之间的顺序，以及 Kinematic Chain 在它那个空当里的位置，只来自源码（`CKCallbackFunctions.cpp` 的类循环按类编号升序走，编号在 `CKDefines.h`；审核把 Target Camera 和 Curve Point 两行对调，下标仍然全部相同）；Op 在重写之后不再丢状态，真调用零差异。手写的 `tests/data/time_messages.trace`（数值是编的，自检通过）和 CTest `reck2_oracle_replay_time_messages`：Delayer 读它那次调用自己的帧时间（`dt` 行，和记录的不同）和一个游离局部参数的 `s` 值、Switch On Message 读所有者的消息，两次真调用都相同；`ck_test` 加了 Time 的字符串函数的两例，和不按时间的 Linear Progression 的加载（函数换成 `LinearProgression`，输入 0 改名 “Number of Frame”、输出 0 改名 “Current Frame”，两个都改成 Integer：`CKObject::SetName` 和 `CKParameter::SetType` 只有这一例检验）。反证（不进仓库）：帧时间乘 1.001，四个时间块的每次真调用都报出差异；`s` 值的字节各翻一位（审核另外做了全部取反和清零）：两份轨迹都报出差异，但只是读到这些值的真调用里的一小部分（多数这样的真调用对取到的值不敏感，见下面“没验证的”）；把 `CKObject::SetName` 换成空函数，`ck_test` 的 Linear Progression 一例失败；消息给空表，收到了等着的消息的那几次 Switch On Message 报出差异。
  - `reck2-proto-check`：`fn` 不比之后，以前的原型按原型的计数和 `h6` 的参考相同，“文件残留”那几行又是它们仅有的不同（第 1 关的列表只列前 20 条，有一条被下面这种挤出去了）；新的不同只有一种：Linear Progression 的每一条实例行都是输入 0 的名字不同（文件里是加载回调改过的 “Duration”，新建的实例没有经过加载，是原型的 “Time”，`LinearProgression.cpp` 的 `LinearProgressionCallBack` 里 `pin->SetGUID(CKPGUID_TIME, TRUE, "Duration")`）。重放检验不了这次改名：结构行写在 CK 加载之后，文件里的名字和类型已经是回调改过的，重放里的条目也就是这样，回调再设一遍什么也不改（审核把 `CKObject::SetName` 和 `CKParameter::SetType` 换成空函数，两份轨迹的输出逐字节不变）；改名只由 `ck_test` 的一例检验。这里不加豁免（和 H7 的 `fn` 一样），留给主会话定：要不要让这个工具对加载回调改名的项不比名字。
  - 没验证的：`dt` 在两份数据里每条记录都一样（固定 tick），调用自己的 `dt` 行一行也没有（只有手写轨迹里有一行），所以“帧时间按记录给”只被一个常数检验过，帧时间变化的路径只由反证看过；收到消息的 Switch On Message 调用很少；`s` 值里在别的根脚本走法里、和状态库的值不同的情况在两份数据里是零（状态库的值从没过时），所以 H4 担心的“过时”没有在数据里出现过；调用之后把值放回去这条规则在数据里分不出有没有（反过来不放回去，两份数据的结果也一样），只有 `oracle-trace.md` §8 写的理由；用了 `s` 值的真调用大多对这个值不敏感（反证里只有一小部分报出差异，多数是来源浮动的 Test），所以它们和记录相同不说明取到的值对；游离的输入参数和运算输出的 `s` 值不用（门照旧挡）；Linear Progression 的旧函数和非时间版、Timer 的旧函数没有一次调用；`CKObject::SetName`、`CKParameter::SetType` 在数据里检验不出来（加载回调设的名字和类型条目本来就有），只由 `ck_test` 的一例检验；世界对象的等消息计数没有读者；Op 的旧实例（两个局部参数）走不到重建；Op 重写之后的第二次加载消息也没有被检验：`Buffer` 局部参数的字节在重写时留在状态库里，第二次加载算出的就是已经在那里的值，把 `RealKernels::reload` 换成什么也不做，两份数据的输出逐字节不变，CI 也没有这样的手写例子；“重建了多少个块的状态”数的是发出的消息，不是变了的状态。CK 不重发这个消息、状态一直在；要不要保留重发留给主会话定。
  - 主会话的裁定（2026-12-20，主会话自己重建、重放过新旧轨迹和手写轨迹，输出和复审的逐字节相同）：（一）根脚本被重写之后给 Op 再发一次加载消息，保留：Op 的状态（存下来的函数指针）只由它的局部参数和类型决定，重写如果带来了类型的变化，CK 那边是它自己的回调重算的，重放看不到那次回调，所以按现在的值重算一遍是忠实的做法；它仍然列在“没验证的”里（数据和 CI 都分不出发没发）。（二）`reck2-proto-check` 对加载回调改掉的名字（Linear Progression 的输入 0）不加豁免：和 `fn` 不同，名字没有别处更强的检查（结构行是加载之后写的，读回对不出回调改没改），所以照旧列为不同并在这里说明；改名本身由 `ck_test` 检验。（三）`reck2_ck` 在 GCC 和 Clang 上加 `-ffp-contract=off`，接受：把手层自己的浮点和外面的源码用同一条规则。（四）从现在起参考数据是重新导出的两份轨迹，参考输出是 `reck2-data/h9/main-*.out`；旧的两份轨迹留到 H10 落地，只用来检查旧格式仍然能读。复审留下的四处小事交给 H10 顺手做（见 H10 的“H9 留给这一步的”）。
  - 外面的问题（只记，不处理）：新导出的 L6 运行以退出码 0 结束，S8 时公测录像的重放以 3 结束（录像和重放的差别）；这次关掉了粒子的灯光更新，是不是因此不同没有查。

### H10 帧一级的导出和帧驱动（要动实验树；两次提交）

- 分两次提交（主会话 2026-12-20；这一步是这一轮里最大的，导出和驱动分开，各自能对）：
  - 第一次提交（H10a）只做导出这一侧：导出器的帧记录、格式文档和自检脚本、重放的读取；两关用和 H9 相同的宿主开关重新导出。重放先不驱动，只读新记录并核对它们自己对得上：每帧记录的执行顺序等于这一帧里执行记录的顺序；每条执行之外的标志变化落在某条记录的开头差异能解释的范围里；每种新记录的数目进报告。完成：新文件上三遍对照零差异，前面各步的结果在新文件上不变，旧格式仍然能读。
  - 第二次提交（H10b）做 reCK2 的行为管理器和帧驱动，对着第一次提交导出的帧记录；完成标准是下面“完成”那一条。

- H9 留给这一步的（主会话 2026-12-20）：
  - 手写的 `time_messages.trace` 里再加一次不带自己 `dt` 行的时间块调用，放在那次带 `dt` 行的调用之后：它必须读到记录的帧时间，这样记录那条路和“调用之后把帧时间放回去”都有 CI 的检查。
  - `RealBlock` 里把 `needs` 放到两个布尔之前，行里漏写一个值时不会把掩码悄悄变成布尔。
  - `real.cpp` 里 `load_reads` 上面的注释重排，并改成“输出或局部参数”才看是不是不透明类型；被状态库拒绝的 `s` 值的报错写成“在结束于第 N 行的记录里”。
  - Switch On Message 的新条件（所有者在对象表里有一行）在数据里一次也不触发、没有测试：这一步有了对象列表之后，要么给它一个手写的场景，要么照实留在“没验证的”里。

- 导出器加帧记录（调查报告的估计：要在参考实现的五个文件里加新的挂接点）：每帧的开头、对象列表和脚本列表的变化、执行之外的标志变化及其原因、消息的发送和投递。

- 结果（H10a 实现时）：
  - 导出器（`tools/oracle/CKDiagOracle.cpp`）加了帧记录，格式写在 [`../spec/oracle-trace.md`](../spec/oracle-trace.md) §4.4：`frame`（行为管理器的 `PreProcess`）、`pass`（`ManageObjectsActivity` 之后：帧时间、它读的下一帧计数表，按表的遍历顺序）、`objects` / `scripts`（对象列表和各对象的脚本列表，变了才写）、`order`（`CKBeObject::ExecuteBehaviors` 执行的脚本，按顺序）、`endframe`（各管理器的 `PostProcess` 之后）；记录之外写状态位的 `flag` 行（之前、之后、写法、帧里的位置）：`CKBehavior::Activate`（激活那一遍、宿主、别的脚本的块都经过它）、激活那一遍清下一帧标志、`CKScene::ActivateScript`、消息管理器唤醒等消息的块（清 `WAITSFORMESSAGE`、激活它的输出）；`objnext`（`AddObjectNextFrame` / `RemoveObjectNextFrame`）、`send`、`deliver`。挂接点在 `CKBehaviorManager.cpp`、`CKContext.cpp`、`CKBeObject.cpp`、`CKScene.cpp`、`CKMessageManager.cpp` 和 `CKBehavior.cpp`（`Activate`），都经补丁脚本加，头文件不加成员（只用公开的取值函数）；补丁脚本连跑两次，第二次全是 `unchanged`。行在发生时直接写，所以一条开着的记录期间写的行排在那条记录之前，带 `in=`；对象在一条开着的记录的走法里时不写 `flag` 行（那条记录的行里有它）。格式号仍是 1，`stats` 多五项，`check_trace.py` 核对帧记录的位置、顺序、tick 和 `order` 行。
  - 两关用和 H9 相同的宿主开关重新导出（本机 `reck2-data` 下的新文件夹；H9 和 S8 的文件不动），都过 `check_trace.py`。
  - 重放（`tools/oracle-replay/frames.cpp`，两种构建都读）只读、核对，不驱动：每帧开头照旧在 tick 变的时候，执行哪些根脚本照旧按记录。核对的是（`oracle-trace.md` §8“帧记录在重放里”）：`order` 行里被跟踪的脚本按顺序等于这一遍里 `in=-` 的记录（问题）；`order` 是对象列表排开的脚本列表的子序列；`objnext` 加起来等于 `next=`；`pass` 之后的对象列表等于之前的加上、去掉 `next=` 说的；`pass` 内的记录的 tick 和帧时间是这一帧的，`endframe` 之后的记录（宿主执行的）tick 是上一帧的；每个活着的根脚本种类 0 到 2 的项从上一条记录结束起跟着 `flag` 行和每帧开头的清除走，`flag` 行写过的位在下一条记录开头（最后一条记录之后的，在 `final alive` 的镜像上）不在算问题，`x` 行按“由这些解释了 / 期间有 `activate-reset` / 没解释”计数；落在没有活着的走法里的对象上的 `flag` 行（还没执行过的脚本、已经放手的根脚本的对象），最后一行留下的状态位等第一个含这个对象的结构块的镜像来比（计数：相同、不同、到最后也没出现）。文件没有帧记录时输出不多一行。
  - 完成标准（数字只在报告里）：新文件上两种构建三遍对照零差异；每帧 `order` 等于这一遍的记录，没有不等的；落在活着的走法上的 `flag` 行，写过的位在下一条记录开头或关闭时的镜像里不在的是零；落在没有活着的走法的对象上的，按第一个镜像相同、不同、没出现分别计数（这一半只是计数，不算问题：期间父脚本被重置时子行为的改动没有行；`CK_ID` 到那时已经给了别种对象的计为没出现）；`objnext` 和 `next=`、对象列表和 `next=` 全部对得上；以前各步的结果在新文件上不变（每个真调用和记录相同，类型下标全部相同，`reck2-proto-check` 只有文件残留和 Linear Progression 改名那几种不同，行号变了）；旧的两套文件（S8、H9）和六份旧的手写轨迹的输出和 H9 的参考逐字节相同，`time_messages.trace` 因为下面那条改动而变。CI 的手写版本是 `tests/data/frames.trace`（`oracle_replay_test` 里一例相同、两例反证：`order` 换了顺序、`flag` 行的位到不了下一条记录，各报一处问题）。反证（不进仓库）：真实轨迹副本里 `order` 行换两个脚本，重放和 `check_trace.py` 都报出；一条 `activate-reset` 的 `flag` 行多一位，重放报出那条记录开头缺这一位；改动落在还没有记录的脚本上的 `flag` 行，第一个镜像的比较计为不同。
  - 数据里看到的、记录之外又没有 `flag` 行的写（只计数，不处理）：宿主（BallanceMMO 的变形工具 `trafo_tool.hpp`）直接调 `ModifyFlags` 给脚本设下一帧标志，表现为之后那条 `flag` 行“之前有没记下的写”（按出问题的项核对过源码）；物理插件的碰撞监听（`PhysicsCollisionDetection.cpp`、`PhysicsContinuousContact.cpp`，在物理模拟的回调里 `ActivateOutput`）激活块的输出，表现为没解释的 `x` 行（按块名核对过源码）；按钮块输入的没解释的 `x` 行出现在宿主的菜单驱动按 Start、选关的帧里，原因是推断的，没有找到宿主代码里的那一处；`activate-reset` 里 `Reset` 对子行为、IO、链接的改动没有单独的行（H10b 预测）。
  - H9 留给这一步的：`time_messages.trace` 加了第二个 Delayer，在带 `dt` 行的那次调用之后调用、不带 `dt` 行，读到的是记录的帧时间（两种构建的输出因此多一次调用）；`RealBlock` 和重放的 `RealKernel` 里 `needs` 放到两个布尔之前，表里没有自己状态的行不再写布尔；`load_reads` 上面的注释重排，代码写明只对输出和局部参数看是否不透明，状态库拒绝 `s` 值的报错写成“在结束于第 N 行的记录里”。Switch On Message 的新条件（所有者在对象表里有一行）仍然一次也不触发、没有测试：对象列表这一步只读不建，留给 H10b。
  - 顺手发现的：带把手层的四个 CTest（`counter_v1`、`calculator`、`operation`、`time_messages`）的期望正则里有分号，CMake 把它切成一张表，表里任一段匹配就通过，所以这几个测试比写的弱（把“调用之后放回帧时间”这一步拿掉，`time_messages` 照样通过）。分号换成了 `.`，`tools/CMakeLists.txt` 里写了这条规则；四个测试照旧通过，拿掉放回那一步之后 `time_messages` 失败。
  - 没验证的：驱动（H10b）；没有经过上面几处的写只能从“之前有没记下的写”和没解释的 `x` 行看出来；`untraced` 的执行出现在一遍里时（数据里是零）`order` 的比较会把它算成不等；`deliver` 和 `send` 只计数；`objects` 行只在 `pass` 之后和执行循环之后看，一遍当中的变化分不出时刻；第一帧之前（宿主加对象、加载）的对象列表不知道。
- reCK2 的行为管理器（每个 VM 一个）：对象列表和它的排序、下一帧的计数表、激活那一遍、按脚本列表执行、每帧开头。解释器的激活、重置、下一帧激活第一次被驱动。
- 完成：每一帧预测的执行顺序等于记录；由调度器引起的标志变化全部被预测到，其余按原因计数。**报告必须按规则数出事件的次数**：两份轨迹里激活类的事件很少，这一步可以在很少被触发的规则还是错的情况下通过。

- 结果（H10b 实现时）：
  - 核心：`include/reck2/interp/manager.hpp` 的 `BehaviorManager`，每个 VM 一个（`reck2::vm::Vm::manager`），照 `CKBehaviorManager.cpp` 和 `CKBeObject::ExecuteBehaviors`，规格是 [`../spec/graph-bytecode.md`](../spec/graph-bytecode.md) §8.5：对象（按 `CK_ID` 的世界对象，管理器只记优先级和脚本列表）、对象列表（追加之后用 `ck_qsort` 按优先级降序排）、下一帧计数表（`NextFrameTable`：`XSHashTable<int, CK_ID>` 逐步照做，遍历顺序就是 CK 的桶序）、`begin_frame`（`PreProcess`）、`begin_pass`（帧时长、`ManageObjectsActivity`、激活轮）、`next_script`（执行循环一次一个脚本，调用者执行；没有脚本跑的对象 `RemoveObjectNextFrame`）。解释器多了 `reset_execution_time`（`CKBehavior::ResetExecutionTime`），`apply_next_frame` 返回它做没做。
  - 重放（`tools/oracle-replay/frames.cpp`，两种构建都做，规则写在 [`../spec/oracle-trace.md`](../spec/oracle-trace.md) §8“帧驱动”）：世界做的事是输入（`objects` 行的优先级，`scripts` 行的脚本列表，`objnext` 行，激活轮以外的 `flag` 行经 `activate` / `request_activation` 或照写位落到条目上），管理器做的事是预测（`next=`、`begin_pass` 之后的对象列表、激活轮处理的脚本和它们的位、执行顺序），不对就是差异，进 `RESULT`。执行循环的下一个脚本在上一个跑完时就定下，在读下一条记录之前（记录执行完才写出，它执行时写的行排在它前面）。从没执行过的脚本在 `scripts` 行建占位条目（只有 `CK_ID` 和 `SCRIPT` 位，状态位来自它的 `flag` 行），它的第一个结构块接过这个条目。有帧记录的文件在 `frame` 行开始每帧（`begin_frame`），不再按 `tick`。H10a 的 `frames:` 核对原样保留，输出多四行 `driven:`。
  - 完成标准（数字只在报告里）：两份新轨迹、两种构建，三遍对照零差异；每个 `pass` 的 `next=` 都等于管理器的表（项、计数、桶序），`begin_pass` 之后的对象列表除了第一条 `objects` 行（场景开始时的 `AddObject`，没有挂接点，采用并计数）都等于预测，每一遍激活轮处理的脚本（顺序、重置、位）都等于 `pass` 段的 `flag` 行，每个 `order` 行都等于管理器跑的脚本，每条这一遍里的记录都是管理器接下来要跑的脚本；占位条目留下的状态位和脚本第一个镜像全部相同。种类 0 的 `x` 行不再有“没有预测到”的（H10a 里“期间有 `activate-reset`”的那些现在都已经在状态库里：重置的效果由管理器做出来了），种类 1、2 剩下的正是 H10a 按原因列出的那些（物理插件的碰撞监听激活块的输出、菜单驱动按的按钮）。每条规则触发的次数在报告里；`ResetExecutionTime` 两份数据里都没有清掉任何位（`PreProcess` 已经清了），没有被数据检验；激活轮里不带重置的激活两份数据里是零，只有手写轨迹检验；停用和带重置的激活都有。
  - 没有行的写（只计数，在激活轮之前采用）：L6 里宿主的 `activate-reset` 之前的空当，以及一次大的场景变化里列表上一批脚本有 `DEACTIVATENEXTFRAME` 却没有激活轮的行。后者的原因按源码核对过：BallanceMMO 的 `sector_placement.hpp` 在 `CKScene::DeActivate` 之后紧跟一次 `ModifyFlags` 清三个下一帧位，没有挂接点。规则写成：列表上的脚本有激活或停用的下一帧位、`pass` 段却没有它的行，CK 那边这些位已经被清掉（激活轮清它们总会改变状态位，重置总会写行），这里也清掉并计数。
  - 反证（不进仓库）：管理器用稳定排序代替 `ck_qsort`，两份数据上“对象列表”的预测各有若干次不对，正好是报告里“把同优先级排得和稳定排序不同”的排序次数，`interp_test` 的同优先级一例也失败；激活轮不重置，两份数据都报出激活轮不对（只在 `LAUNCHEDONCE` 这一次才置上的那几遍），重置对整张图的效果则表现为种类 0、1、5 的 `x` 行又回到“没有预测到”，`interp_test` 失败；激活轮不清下一帧位，两份数据、手写轨迹和测试都报出；执行循环改成记录来了才定下一个脚本（不提前），两份数据的表和列表预测不对（最后几个没有脚本跑的对象不再被移出），手写轨迹的执行顺序不对（跑着的脚本激活的、已经走过的脚本被算成这一帧就跑），测试失败。
  - 测试：`interp_test` 两例（计数表的桶序、线性探测、翻倍、`Clear` 不缩小；管理器追加后排序含同优先级、激活轮、执行循环、空闲对象被移出）；`tests/data/frames.trace` 加了第三帧和一个脚本：它在第二帧由正在跑的脚本激活，列表里在前面，所以第三帧才跑（第一条记录），`oracle_replay_test` 的三例跟着改（同一份文件零差异、两种反证各报一处问题和一处差异）。
  - H9 留下的最后一项：Switch On Message 的“所有者在对象表里有一行”这条规则仍然一次也不触发，没有测试。管理器的对象是世界对象，不进对象表，所以帧驱动也碰不到它；照实列为没验证的。
  - 输入那一侧：激活、重置、`ActivateScript` 的位落到条目上之后不是 `flag` 行的“之后”算差异（数据里是零）；`scene` 的参数是从“之后”推出来的，它对不对主要由下一次激活轮检验。占位条目上的重置只看得到标志字（报告里单列这一数）。重放为了计数另走一遍 `ManageObjectsActivity` 会做的事（`manage_preview`：加进、移出、排序前的顺序），预测本身只用管理器的结果。
  - 只会造成假差异、不会造成假通过的、没有走到的路径：这一遍里一条记录不能对照或有差异时，管理器读到的根脚本标志是过时的；根脚本放手释放了条目之后，脚本列表里留着失效的把手，到下一条 `scripts` 行才换；`next=` 不对时表不按文件重来，错带进这一遍的对象列表（列表随后采用文件的）。
  - 没验证的：角色（`ProcessAnimation` 和角色不被移出，管理器不知道类）；`AddObject`、`RemoveAllObjects`、`SetPriority` 的重排、`SequenceDeleted`（没有调用者，没做；对象列表的这些改动在重放里按“没有挂接点”采用）；表里已经不在的对象（CK 跳过、管理器只在没有记录时跳过，数据里没有出现）；一遍当中脚本列表或对象列表被改；两遍之间 `objects` 行没写出的优先级变化（数据里没有优先级改过）；`drop`、`untraced` 的脚本出现在执行顺序里（数据里是零）；宿主在 `endframe` 之后自己执行的根脚本不经过管理器，照记录重放。
  - 主会话的裁定（2026-12-20，主会话自己重建、重放过三代轨迹和八份手写轨迹，两种构建，输出和审计的逐字节相同）：（一）“记录之外、激活那一遍之前的写入”和“标志行的缺口”照旧按原因计数，不算差异：它们是宿主（BallanceMMO 的换场景代码直接清下一帧标志）的写入，导出器没有挂钩，reCK2 不该也不能预测宿主做什么；预测本身（下一帧的表、对象列表、激活、执行顺序）任何不同都是差异，这一条不变。（二）导出器暂不给这种 `ModifyFlags` 写入加挂钩：要再导出一次，而它不改变任何预测；以后若要把宿主写入也当输入，再加。（三）实验树里 `CKDiagOracle.cpp` 和仓库的逐字节相同，H10a 审计提的“恢复是否等于改之前”不再追。（四）审计的整理项（单元测试分不出保序删除和交换删除、`ResetExecutionTime` 只有数据之外的检查、工具里重走一遍 `ManageObjectsActivity`、激活计数的单位混在一行）留给下次改这些文件的步骤。现在的参考数据是 `reck2-data/h10/lvl1.trace`、`l6.trace`，参考输出是 `reck2-data/h10/main-*.out`。

## 怎么跑

- 串行，一步一次本地提交；实现由 Opus 做，Fable 审计，和第一轮一样。步骤自己不推送，主会话在两批之间检查、扫隐私、推送。
- 分批：H1 + H2；H3；H4；H5 + H6；H7 + H8；H9；H10（H10a、H10b 两次提交，一批）。H3 单独一批：它的完成标准里有新的 CI 任务和按固定提交拉取，只有推送之后才看得到结果，所以主会话推送 H3、看到 CI 通过之后才开始 H4。

## 这一轮不验证的

- 碰数组、组、实体、渲染、粒子、声音、输入、物理、别的脚本的块：大部分调用仍然是回放。
- 零售的 CK2：每一处对照都是和 Ballanced 比。
- 加载以外的回调（附着、分离、重置、暂停和恢复、换场景、激活脚本等）：轨迹里没有。
- 加载回调之间的顺序；对象编号的分配顺序（重放里用的是轨迹里的编号）；销毁和拷贝的顺序；延迟销毁；编号重用。
- 运行时的结构编辑；嵌套执行；迭代上限；数据里没出现过的情况。
- Random（没有固定种子）；Bezier Progression（曲线的内容轨迹不记）；TT_Timer（用插件管理器自己的状态）。
- 把手层在 GCC / Clang / Linux 上和真实数据对（那里只有编译和手写材料的 CI）；32 位；整个 Logics 插件的链接；数组块；BML+。
- 一个进程里多个 VM 同时跑没改的积木块（块自己带全局）；把手字段的快照和回滚。
- 积木块里出错：Ballanced 在 MSVC 下把错吞掉当成正常返回，这里是报告后终止，记为已知的不同。
- 浮点：外面的源码用轨迹那次构建的选项编，机器码相同（见“每一步都要遵守的”）；把手层自己的浮点代码不在这个保证里。Threshold、Interpolator、Calculator 这些浮点块是第一批能暴露问题的。

## 已经核对的事实（2026-12-19，主会话）

- 导出两份轨迹的实验树里，CK2 的提交和本机参考副本相同，**但有本地改动**：十几个文件，包括 `CKBehavior.cpp`（改动最大）、`CKBehaviorManager.cpp`、`CKBeObject.cpp` 和五个头文件。改动是实验用的“执行计划”和“原生帧”两套代码（轨迹头里记着这两个开关都是关的）、诊断用的导出器。其中 `CKBehaviorIO.h` 里内联的 `Activate` 被改过（只在原来没激活时置位，并通知执行计划）；开关关着时它的效果应当和原版相同，但这些改动主会话只看了头文件的差异，源文件的没有逐行读。所以“轨迹等于干净的参考实现的行为”是有前提的，这个前提没有核实；Logics 的积木块源码和参考副本逐文件相同；VxMath 的源码和参考副本相同，没有本地改动；标准运算库是 `doyaGu/CKParameterOperations` 的一个固定提交，没有本地改动。提交号见 H3。
- “上一帧执行过”标志：在 `CKBehavior::Execute` 和 `ExecuteStepStart` 里置位并把行为加进管理器的一张表；`CKBehaviorManager::PreProcess` 和 `RemoveAllObjects` 按那张表清除；`CKBehavior::ResetExecutionTime` 直接清除而不动那张表。
- Interpolator 的加载回调读一个局部参数来选颜色的变体；Calculator 的加载回调改写它的两个局部参数并按版本改一张文件级的函数表。
- SDK 头文件里：`#error` 的两处平台检查；数组单元格和字符串类型的定义；IO 的激活和输入参数的启用是内联地改对象标志；`GetTime` 内联读计时器。Ballanced 头文件里对应的定义不同（指针宽度的单元格、`const` 的字符串）。

## 调查的结果（2026-12-19 夜）

七份只读的调查加一次独立复核；帧标志那一项主会话自己重跑过。细节在本机的报告里，这里只记后面的步骤要用的。

- 四份外部输入在公开仓库里都有轨迹那次构建用的提交（见 H3）；实验树里的积木块源码和这些提交逐字节相同。
- 14 个候选块（Binary Switch、Streaming Event、Sequencer、Nop、Threshold、Counter、Test、Identity、Parameter Selector、Switch On Parameter、Calculator、Interpolator、Op、Mini Calculator）和运算库的两个源文件，对着固定提交的头文件不改就编得过：MSVC 64 位（C++17 和 C++20）、GCC 13、Clang 18。
- 这些块和运算库链接时要的 CK、字符串和 VxMath 符号一共 69 个；把手层这一轮要实现的就是这张表，其余的进 `FatalStubs`。
- 实验树对 CK2 的本地改动（执行计划、原生帧、导出器）在两个开关都关着时不改变行为：这是逐段读出来的结论，没有用干净的构建跑过。
- 一个 tick 是一次 `CKContext::Process`；每帧开头的清除属于 tick 变的地方。L6 那份轨迹里，宿主在管理器执行完之后还自己执行了一些根脚本（H10 要按这个顺序驱动）。宿主还替换了 Random 块、改过一处脚本。
- 计划时说的“标志留着没清”是脚本的错（没有块调用的记录里，它先应用了这条记录自己的行才取样）。重跑的结果：没有一条记录开头带着这个标志。

## 用户的决定（2026-12-19）

问的四件事和用户的原话：

1. 把手层和积木块对着哪套头文件：“用ballanced的头文件”。
2. SDK 的东西能不能进这个公开仓库、CI 能不能在构建时按固定提交拉取：“可以公开/拉取”。头文件既然改用 Ballanced 的，SDK 的东西就不需要进仓库（它的自述条款也不因此改变）；这个回答只用在“CI 可以按固定提交拉取外部输入”上。
3. 积木块源码、标准运算库、VxMath 的源码能不能作构建输入、不改地编：“可以作为输入”。提交用导出轨迹那次构建的。
4. 能不能再给实验树打补丁、把两份轨迹加上新记录重新导出：第一次的回答是“不需要，在原始EnvA不能重放的，认为是tas文件有问题”（问得不清楚，用户以为说的是 TAS 文件）；解释之后用户的回答是“‘能不能改那段记录代码并重新跑这两关’，肯定是要的”。所以可以：H9、H10 在这一轮里。

以下几条是默认做法，用户没有反对：

   - 这一轮的把手层只在 Windows / MSVC 64 位上用真实数据对（轨迹是这样的构建导出的；核心库仍然全平台）；
   - 没改的积木块带的可变全局列为已知例外，有真块时一个进程一个 VM；
   - 积木块里出错不吞掉；
   - 每帧的对象列表的排序沿用 `RECK2_SORT`（第一轮的计划已经这样写）；
   - Ballanced 的 CK2 回归测试这一轮不引入；
   - “所有 CK API 保到源码级”包括公开的数据成员、类的继承关系和虚函数顺序。
