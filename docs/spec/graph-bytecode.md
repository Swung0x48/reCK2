# 图字节码规格（草稿 0，2026-12-19）

> 状态：草稿。§2–§4 的程序部分已经实现（`include/reck2/program/`，第一轮 S2），§6 的编辑操作也已实现（`edit.hpp`，第一轮 S3），§5 的编码也已实现（`include/reck2/codec/`，第一轮 S4），§8 的状态库和图状态镜像也已实现（`include/reck2/state/`，第一轮 S5），§8.3 的参数值语义也已实现（`include/reck2/value/`，第一轮 S6），§8.4 的 0 档调度器和核函数接口也已实现（`include/reck2/interp/`，第一轮 S7），并用 Ballanced 的对照轨迹逐次重放过（`tools/oracle-replay`，第一轮 S9，见 [`oracle-trace.md`](oracle-trace.md) §8）；其余没有实现。设计文档 `../design.md` §3 的展开。
> 依据：Ballanced 的 CK2 头文件（CK2 子模块提交 `18ad761`，没打过补丁的版本）里脚本这一侧 8 个类**自己声明的**公开方法，逐个归类的结果在 [`ck-api-map.tsv`](ck-api-map.tsv)。继承来的和 context 上的接口还没有归类，见 §7 和 §9。
> 范围：行为、行为 IO、链接、参数（输入、输出、局部）、参数运算。数组、实体、消息这些世界对象不在这份里。

## 1. 它要满足什么

1. **和 CK 的图一一对应**：CK API 能表达的每一种图，它都能表达，不多也不少；反过来能还原出同样的 CK 对象关系。
2. **是唯一的源**：`CKBehavior` 这些类只存一个编号，读写都落到这里和状态库。
3. **可编辑**：CK 的每个结构类接口对应这里的一个编辑操作。
4. **可直接执行**：0 档解释器照 CK 的调度规则（设计文档附录 A）在它上面跑。
5. **程序和状态分开**：程序部分只在编辑时变；状态部分每帧在变，放在状态库。

## 2. 条目，以及每个条目的程序字段和状态字段

```mermaid
flowchart TB
  M["模块（一个 CKContext 一份）"]
  R["根脚本 = 没有父图的行为"]
  B["行为：图 / 函数块"]
  IO["行为 IO（输入 / 输出）"]
  L["链接"]
  PI["输入参数"]
  PO["输出参数 / 局部参数"]
  OP["参数运算"]
  PR["原型导入（GUID + 版本 → 核函数和效果签名）"]
  M --> R --> B
  B --> IO
  B --> L
  B --> PI
  B --> PO
  B --> OP
  B -. "函数块引用" .-> PR
  L -- "从 IO 到 IO" --> IO
  PI -- "来源" --> PO
  PI -- "共享来源" --> PI
  PO -- "去向（有序）" --> PO
  IO -- "从它出发的链接（有序）" --> L
  OP -- "两个输入、一个输出" --> PO
```

下面“程序”指只有编辑操作能改的字段，“状态”指放在状态库、执行时会变的字段。除了原型导入，每个条目在 CK 里都是一个 `CKObject`，所以都另有名字和对象标志字里属于程序的位（见本节末尾的标志字拆分）。

每个 `CKObject` 条目另有一个程序字段：世界给的 `CK_ID`（`object_id`，世界没给时为 0）。模块不分配 `CK_ID`。新建的条目带对象标志的“可见”位（`CKObject::CKObject` 设上，`CKObject.cpp:64`）；新建的行为是没有原型的函数块，带 `BUILDINGBLOCK | TOPMOST | USEFUNCTION`（`CKBehavior.cpp:1530`），进父图时 `TOPMOST` 被清掉。S2 的底层构造函数原先不设这两样，S3 补上了。对象标志的“名字共享”位（`NAMESHARED`）跟着 `CKObject::SetName(name, shared)` 走（`CKObject.cpp`）：新名字和旧名字是同一个指针时什么都不变（这里只看得出两个都是 NULL 的情形）；新名字是 NULL 时名字成 NULL，这一位清掉；否则按 `shared` 设上或清掉。`InitFromPrototype` 给块、IO、参数起名和 `CKParameterOperation::Update` 给运算及其参数起名都用共享名字，名字不是 NULL 时会设上它；`CKParameterIn::SetType` 带新名字时用不共享的名字，会清掉它；复制时跟着源条目。

名字可以是 NULL，和空串不同（S4 定下）。CK 分得开：`CKObject::SetName` 存 `CKStrdup(Name)`，`CKStrdup` 只对 NULL 返回 NULL（`CKGlobals.cpp:763-771`）；读的一方也看得出：对象参数的字符串函数遇到 NULL 名字写空串并返回 0，遇到空串返回 1（`CKCallbackFunctions.cpp:969`），`CKContext::GetObjectSecureName` 给名字编号时跳过 NULL 名字（`CKContext.cpp:1572`）。链接和 `CKParameterOperation::Reconstruct` 新建的参数名字是 NULL（`CKParameterOperation.cpp:60-75`）。原型里 IO 和参数的描述也可以没有名字：`CKBehaviorPrototype::DeclareLocalParameter` 只在 `name` 非空时才存它，`CKPARAMETER_DESC` 和 `CKBEHAVIORIO_DESC` 的名字默认是 NULL（`CKBehaviorPrototype.cpp`），积木里 `DeclareLocalParameter(NULL, ...)` 很常见；`InitFromPrototype` 用 `SetName(NULL, TRUE)` 给这样的条目起名，名字留 NULL，`NAMESHARED` 不设。`CKParameterManager::OperationCodeToName` 遇到不认识的代码返回 NULL，`Update` 照样交给 `SetName`。块自己的名字是原型的 `XString`，从不是 NULL。所以条目的名字是 `Name`（`std::optional<std::string>`，`std::nullopt` 就是 NULL），构造函数和建条目的编辑操作收 `NameView`；S2 原先用 `std::string`，分不开。

**行为**
- 程序：
  - 种类（图 / 函数块）、原型 GUID 和版本、兼容的类、优先级、所属对象、父图、目标参数；
  - 有序列表：输入 IO、输出 IO、输入参数、输出参数、局部参数；
  - 图：有序的子行为、有序的链接、有序的参数运算；
  - 函数块：四项（S3 定下）。
    - **报出的原型**：GUID 和版本（`BehaviorBlockData::m_Guid` / `m_Version`），引用一个原型导入；GUID 为 0、版本为 0 时为空。`SetPrototypeGuid`、`SetVersion` 只改它，不重新绑定（`CKBehavior.cpp:2379-2382`、`:605-608`）。
    - **绑定**：`InitFctPtrFromPrototype` 最后一次从哪个原型导入绑定的。回调掩码只有这一处写（`CKBehavior.cpp:558`，存盘也不写它），回调参数也是，所以它们由“绑定”推出来，不单独存。
    - **执行函数、回调**：各是一个“核”引用（`Kernel`）：要么是某个原型导入的函数（或回调），要么是宿主向解释器登记的编号（不是任何原型给的函数，比如 BallanceMMO 运行时换掉的随机数块函数），两者都空就是没有。绑定把它们设成该原型的（原型没有函数时执行函数不变，`:574-577`）；`SetFunction` / `SetCallbackFunction` 逐个替换。所以报出的原型、绑定、执行函数、回调四者可以互不相同。
    - 回调参数 `m_CallbackArg` 是宿主指针，不进程序。
  - 标志里属于程序的位：是脚本、有优先级、用函数、有兼容类、可变输入 / 输出 / 参数、顶层、是积木块、发消息 / 收消息、可指定目标、各种“内部创建”、锁定、自定义对话框。
- 状态：
  - 标志里属于状态的位：活着、在等消息、在栈里、上一帧执行过、下一帧激活 / 停用 / 重置、启动过一次；
  - 图：在途的链接表（有序）、迭代栈和下标；
  - 上一次执行的耗时（只用于性能统计；状态库不存它，见 §8.1）。

**行为 IO**
- 程序：方向（对象标志的 IN / OUT 位）、名字、所属行为、**从它出发的链接（有序）**。
  - 后一项是 `CKBehaviorIO::m_Links`。同帧传播按这个列表走（`CKBehavior::FindNextBehaviorsToExecute`），它的顺序推不出来：`CKBehaviorLink::SetInBehaviorIO` 把链接追加到新起点的列表末尾，和图里链接的顺序无关。
- 状态：活跃位。
  - 草稿 0 这里还写了“旧标志”。`CKBehaviorIO` 没有这样的字段：`SetOldFlags` / `GetOldFlags`（`CKBehaviorIO.cpp:138-149`）只是把对象标志里的 IN / OUT / 活跃三位换一种编码读写。

**链接**
- 程序：起点 IO、终点 IO、初始延迟（CK 里是 16 位有符号数，`CKBehaviorLink.h` 的 `short m_InitialActivationDelay`；构造时为 1）。CK 叫起点 `m_InIO`、终点 `m_OutIO`。
- 状态：当前延迟计数、旧标志（在延迟表里、本帧触发过）。

**输入参数**
- 程序：类型、名字、所属者（行为或参数运算）、来源（直接来源：一个输出参数或局部参数 / 共享另一个输入参数的来源 / 没有）。
  - 来源和 CK 一样是一个引用加对象标志的共享位（`CKParameterIn` 里 `m_OutSource` / `m_InShared` 是一个联合）。
  - 草稿 0 这里还有“就是所属对象”标记：Ballanced 只在局部参数上设这一位（`CKParameterLocal::SetAsMyselfParameter`，`CKParameterLocal.cpp:43`），输入参数上它只是对象标志里的一位，不是单独的字段。
- 状态：禁用位。它自己没有值，值在来源那里。

**输出参数、局部参数**
- 程序：类型、名字、所属者（行为或参数运算）、有序的去向（只有输出参数有）、标志（是设置、是参数运算的输出、局部参数的“就是所属对象”）。
  - **去向是输出参数或局部参数，不是输入参数**：`CKParameterOut::AddDestination` 收的是 `CKParameter *`，而 `CKParameterIn` 派生自 `CKObject`，不是 `CKParameter`（`CKParameterIn.h:40`）。输入参数是去读来源，不是被写。草稿 0 的图和 §5 的例子把去向画到了输入参数上，已改。
- 状态：值（按 CK 的字节布局；字符串和缓冲区是变长的）、禁用位、用后删除位（见本节末尾）。

**参数运算**
- 程序：运算 GUID、两个输入、一个输出、所属行为。三个参数不在任何行为的列表里。
  - 运算函数不是程序字段：`CKParameterOperation::Update` 按运算 GUID 和三个参数当时的类型向参数管理器查一次（找不到再把两个输入对调查一次，并记下对调），记在对象自己身上（`m_OperationFunction`、`m_HasOperationFunction`），CK 没有直接设它的接口，也不存进文件。`Update` 只在四个地方调（`CKParameterOperation.cpp`、`CKBehavior.cpp`）：加载时（`CKBehavior::HierarchyPostLoad`）、`Reconstruct`、不带文件的 `Load`（从一个状态块装回，`file` 为 NULL）和 `RemapDependencies`（复制之后把引用换成副本时）；之后改了类型或登记表，绑定都不变。
- 状态：绑定（第二轮 H8）：`Values::bind` 照 `Update` 查一次，把查到的函数在类型登记表里的编号和“对调”记进状态库（§8.1）；求值只用记下的（§8.3）。结果在它的输出参数里。

**原型导入**
- GUID + 版本 → 核函数、效果签名（设计文档附录 B）。同一个 GUID 的不同版本是不同的导入。

**一个标志字里混着程序位和状态位。** `CKBehavior` 的标志字既有“用函数”这种结构位，又有“活着”这种状态位，CK 用 `GetFlags` / `SetFlags` / `ModifyFlags` 整个读写。这里把两部分分开存，这三个接口按位拆到两边；改到程序位才算一次编辑。

### 标志字的拆分

两个字各有一个状态位掩码，程序位掩码是它的补，所以两者不相交、合起来是全部 32 位，整字读写拆开再合上不丢东西。**判据：脚本执行时 CK 会写的位是状态位，其余的位（包括 `CKEnums.h` 里没有名字的位，比如行为标志的 `0x1000`、`0x2000`）都是程序位**，它们只在编辑、加载、复制、绑定原型时变。**例外有两个**：行为标志的 `0x800` 在 `CKEnums.h` 里没有名字，是引擎补丁给“没人看、保持活着但不执行”的脚本用的（`sdk/patches/0112`），宿主在运行中写它，算状态位；链接的 `ACTIVATEDLASTFRAME` 没有人写，按 `CKEnums.h` 的说明算状态位（见下面对象标志的表）。具名常量在 `include/reck2/program/flags.hpp`。

**行为标志（`CKBehavior::m_Flags`）**，状态位掩码 `0x90F00841`：

| 位 | 名字 | 谁写（Ballanced CK2） |
|---|---|---|
| `0x00000001` | 活着 `ACTIVE` | `Activate`、`CheckIOsActivation`、`CheckBehaviorActivity`、`FindNextBehaviorsToExecute`、`ExecuteFunction`（`CKBehavior.cpp:2692-2693`）、`Reset` 对子行为（`:2247`） |
| `0x00000040` | 在等消息 `WAITSFORMESSAGE` | `CKMessageManager::RegisterWait` / `UnRegisterWait` / 投递，`Reset` |
| `0x00000800` | 没人看所以不执行 `Skipped` | 引擎补丁里的宿主代码，不是 CK2 |
| `0x00100000` | 在栈里 `RESERVED0` | `CKBehavior::Execute`、`CheckIOsActivation`、`FindNextBehaviorsToExecute` |
| `0x00200000` | 上一帧执行过 `EXECUTEDLASTFRAME` | `CKBehavior::Execute`、`CKBehaviorManager` |
| `0x00400000` `0x00800000` `0x10000000` | 下一帧停用 / 重置 / 激活 | `CKScene::ActivateScript`（激活请求，`CKScene.cpp:276-304`）、`CKBehaviorManager::Execute`（应用后清掉）、`CKScene::Init`（`CKScene.cpp:612`）、`CKDebugContext.cpp:71-73`、`Reset` |
| `0x80000000` | 启动过一次 `LAUNCHEDONCE` | `Reset` 设上（`CKBehavior.cpp:2269`）；`Load` 清掉（`:1954`），`Save` 不写出（`:1611`）；没有人单独读它，但 `Activate`（`:1205`）在整个字为 0 时先 `Reset`，靠它知道已经重置过 |

其余都是程序位。几个要说明的：
- **一个节点的记录（`own/record.hpp` 的 `RecordFlags`）只有决定谁执行的那几位**：活着、等消息、下一帧的三位、不执行，加上 `LAUNCHEDONCE`（`Activate` 要用，见上表）。`RESERVED0`、`EXECUTEDLASTFRAME` 是调度自己的记账：调度之外没有人读（积木块、运算、播放器和两个宿主都搜过），所以 `GetFlags` 不保证给出它们；对照用的解释器把它们记在同一个字里；新引擎不产生 `EXECUTEDLASTFRAME`，`RESERVED0` 在块等在图的栈里时有，循环上限打断一帧之后也会留着。
- **锁定 `LOCKED`（`0x20000000`）是程序位**：只有绑定原型时写（`InitFctPtrFromPrototype`，`CKBehavior.cpp:563-571`，沿父图向上传）；存盘时不是积木块的行为在写出的那个字里不带它（`Save`，`:1601-1604`，`m_Flags` 本身不改）；只在编辑和复制时读（`CKBeObject.cpp:706,778`），不影响执行。
- `PRIORITY`（`0x4`）和 `COMPATIBLECLASSID`（`0x10`）只是文件格式的标记：`Load` 把它们去掉（`:1812-1818`），`Save` 按字段临时加上。它们仍算程序位，因为 `SetFlags` 能设上。

**对象标志（`CKObject::m_ObjectFlags`）**：高位在不同的类上意思不同（`0x10000000` 在 IO 上是“输入”，在链接上是 `CKBEHAVIORLINK_RESERVED`），所以状态位掩码按条目的种类给出：

| 条目 | 状态位 | 依据 |
|---|---|---|
| 行为 | 无 | 通用的 `CKObject` 位（可见、私有、名字共享……）只在编辑和生命周期里变 |
| IO | `0x40000000` 活跃 | `CKBehaviorIO::Activate` |
| 链接 | `0x20000000` `ACTIVATEDLASTFRAME` | CK2 和积木块源码里**没有人写它**，按 `CKEnums.h` 的说明算状态位。链接调度用的位在另一个字 `CKBehaviorLink::m_OldFlags` 里，那个字全是状态 |
| 输入参数、输出参数、局部参数 | `0x01000000` 禁用 | 输入参数：`CKParameterIn::Enable`（`CKParameterIn.h:276`，它不是 `CKParameter`），积木块直接调（如 `EditString.cpp:771`）或经 `CKBehavior::EnableInputParameter`（`CKBehavior.cpp:889`）；输出参数：`CKParameter::Enable`，经 `CKBehavior::EnableOutputParameter`（`:1023`，如 `DetectCollision.cpp:185`）。局部参数上没找到调用的地方，同一位按同样的意思归为状态 |
| 输出参数、局部参数 | 另加 `0x08000000` 用后删除 `DELETEAFTERUSE` | `CKMessage::AddParameter` 每次调用都经 `CKParameter::MessageDeleteAfterUse` 设上或清掉它（`CKMessage.cpp:12-21`，`CKParameter.cpp:583-589`），积木块在执行时拿图里的参数调（`SendMes.cpp:94`、`BroadcastMessage.cpp:96`、`SendMessageToGroup.cpp:97`）；消息析构时读它（`CKMessage.cpp:61`）；`CKParameter::Load` 和 `CKParameterOut::Load` 清掉它。输入参数不是 `CKParameter`，它上面这一位不是状态 |
| 参数运算 | 无 | |

参数的其余几位（是设置、是运算输出、就是所属对象、共享）和 IO 的方向位都是程序位。S2 的初版把用后删除算作程序位，审计按上面的写者改成了状态位。

## 3. 编号

- 每个条目在模块里有一个 u32 编号和一个代号（删掉再建时代号加一，防止拿旧编号访问新条目）。删掉的编号后进先出地重用；还指着它的地方留下一个失效的把手，对应 CK 里的悬空指针或悬空 `CK_ID`。列表里的失效把手按 CK 的悬空指针算：它不是空，按位置摘下或替换的操作（`RemoveInput`、`RemoveOutputParameter`、`ReplaceInputParameter` ……，CK 里只判空，`CKBehavior.cpp`）照样摘下或替换它，并把这个失效把手还回去；只有空槽（比如 `ReplaceInput` 放进去的 NULL）被拒绝。CK 存 `CK_ID` 的地方（目标参数）用 `GetObject` 取回，失效时还回空。
- CK 的对象编号（`CK_ID`）不是这里的编号。它的分配和回收顺序是必须照原样保留的语义，由状态库的对象表管；对象表里记着每个 `CK_ID` 对应哪个条目。
- 每个根脚本有一个结构版本号。任何编辑操作让它所在的根脚本的版本号加一。（S3）具体是：
  - 版本号存在每个行为上，只增不减；行为不是根的时候也不清零，所以一个行为离开父图、以后再成为根时，不会和它以前当根时的版本号撞上。
  - “所在的根”顺着父图字段往上找到最上面那个。操作在改动之前和之后各记一次涉及的根：把子行为从图里拿出来，原来的根和新成了根的那个子行为都加一。
  - 链接没有所属字段，按起点 IO（没有起点就按终点 IO）的所属行为找根；参数按所属行为，属于参数运算的按运算的所属行为。
  - 被拒绝的操作不加；整字写标志（`SetFlags`、`ModifyFlags`、IO 的 `SetOldFlags`、链接的 `SetFlags`）只有改到程序位才加；其余成功的调用一般也只在改到程序时加（链接已经在列表里、没有目标可摘、IO 类型没变都不加），换所属对象（`SetOwner`、`SetSubBehaviorOwner`，要走整棵子树）总是加。

## 4. 顺序就是语义

这些列表的顺序会改变执行结果，编码和编辑操作都必须保持：

- 子行为的顺序：活跃子块按这个顺序入栈；
- 链接的顺序：帧开始时按这个顺序扫描；
- 去向的顺序：写输出参数时按这个顺序传播；
- 每个 IO 自己的“从它出发的链接”的顺序：同帧传播时按这个顺序走（`FindNextBehaviorsToExecute`）；
- 输入 / 输出 IO 和各类参数的顺序：积木块按位置访问；
- 参数运算在图里的顺序。

**操作之后的顺序不是调用者给的，是 CK 那套算法算出来的。** 看了 Ballanced 的实现：

- 加子行为：不在就追加到末尾（`AddIfNotHere`），然后把整个子行为列表按优先级重排（`AddSubBehavior`）；改优先级也会让父图重排（`SetPriority`）；加载之后还会排一次。重排用的是 `XArray::Sort`，在这棵 Ballanced 里就是 VxMath 的 `XSort`（`VxMath/include/XSort.h`），**不稳定**：两个同优先级的子行为每排一次就对调一次（9 个以下用选择排序，把最大的换到末尾）。reCK2 直接调用它（`src/program/sort.cpp`）。`XSort` 是 VxMath 重写过的，次序和它以前的 `XDeterministicQSort` 相同：2026-12-25 经 `ck_qsort` 和旧的排序对拍 80 万组（0 到 300 个元素，另有 10 组几千个；带重复键、缺失的行为、会回绕的优先级），MSVC、GCC、Clang 上排列全同。
- **这条重排规则取决于构建选项 `RECK2_SORT`**（S7b，用户 2026-12-19 的决定）。CK 用 `XArray::Sort` 的地方都调 `sort.hpp` 的 `ck_qsort`，用哪个排序由这个选项定，取值在 `sort.hpp` 的表 `SortOptions` 里各占一项：
  - `original`（默认）：上面的 `XSort`，和原版的顺序一样，同优先级的每排一次对调一次。只有这个取值能和 Ballanced 对照。
  - `stable`：同优先级的保持排序前的先后。用的是 `bubble_sort`，不是标准库的稳定排序：优先级相减在极端值上会回绕（`BehaviorPrioritySort`），这时比较不是严格弱序，标准库的结果因实现而异，固定的算法在每个平台上都给同样的顺序。
  - 现在走这个选项的只有图的子行为重排（`SortSubs`）。以后世界里的对象表和数据数组排序也走它。运行时 `sort_option_name()` 返回当前取值的名字。
- 对象的脚本列表按优先级用 `XArray::BubbleSort` 排（`CKBeObject::SortScripts`），这个是**稳定**的（`bubble_sort`）。
- 加子行为**不会**把子行为从原来的父图列表里拿掉，只改它的父图字段。
- 删 IO、删参数、删子行为：按位置删，其余的相对顺序不变。按把手删的接口删第一个匹配的。
- 加子行为还有附带改动：清掉“顶层”位、把所属对象改成父图的（连同整棵子树和“就是所属对象”的局部参数的类型）、可能改父图的兼容类。
- 从图里删链接（`RemoveSubBehaviorLink`）不动起点 IO 的链接列表；只有销毁链接时才从那里拿掉。改链接起点（`SetInBehaviorIO`）从旧起点的列表删掉、在新起点的列表里不在才追加。

所以编辑操作的定义是“做完之后的程序等于 CK 的实现做完之后的样子”，包括重排和附带改动（重排按默认的 `original` 取值）。重排用的排序是不是稳定的会影响同优先级子块的先后，这要作为一致性测试项逐个核对。

## 5. 编码

实现在 `include/reck2/codec/`（第一轮 S4）：`binary.hpp` 是二进制和哈希，`text.hpp` 是文本转储；命令行工具 `reck2-dump` 读二进制、输出文本和哈希。

### 5.1 编码的是什么

二进制编码整个模块，解码回来和原来**逐字段相同**（`codec_test` 逐条目用 `==` 比，再比编号、空闲表、对象、脚本列表、类表）：

- 每个条目的全部字段，包括 `object_id`、对象标志的程序位、函数块的四项、结构版本号；
- 编号：每个编号的代号（活着的和释放了的）、释放了的编号、空闲表的顺序（决定下一个新条目拿哪个编号）；列表和字段里的失效把手原样保留；
- 世界声明的对象（`declare_object`）、各对象的脚本列表、插件加进类表的类（内建的类每个模块都有，不写）。

不编码的：
- 批的状态。批打开时 `encode` 拒绝（它记着的根不是程序）。
- 参数的值。值是状态（§2），由状态库管（§8.1，初值由调用者给）；草稿里的“初值”一节和“类型表”都去掉了，类型 GUID 直接写在用到它的记录里。
- 存储下标（条目在各类数组里的位置）：外面看不到，解码时紧密排放。

### 5.2 字流和记录

- 字流是 u32 的序列；落到文件里每个字按**小端**写成 4 个字节，和平台无关。
- 每条记录的第一个字：低 16 位是记录种类，高 16 位是这条记录的字数（含这个字）。所以一条记录最多 65535 个字；超长时 `encode` 失败，不截断。这限制了一个名字（约 256 KB）和一个行为的列表（全部列表合起来约 32000 个把手）；Ballance 的图远小于此。
- **引用**一律两个字：编号、代号，照原样写。空把手是编号 `0xFFFFFFFF`（代号照写，通常是 0）。失效把手就是代号和那个编号现在的代号不同（或编号已释放）。编号必须在模块的编号数之内：模块发出过的把手都满足，只有手工造的把手不满足，这样的模块 `encode` 拒绝。
- **列表**：一个字的个数，后面每项一个引用（两个字）。
- **名字**：字符串表的下标；`0xFFFFFFFF` 是 NULL。
- **GUID**：两个字（`d1`、`d2`）。有符号数（优先级、初始延迟）按补码写成一个字；初始延迟解码时必须在 16 位有符号数的范围里。枚举（行为种类、参数类别）写成一个字，解码检查取值。

记录按下面的顺序排，每一段的条数写在头里（所以截断的字流一定解不出来）：

| 段 | 记录种类 | 字段（头字之后） |
|---|---|---|
| 头 | `1` Header | 魔数 `0x324B4352`（小端字节是 `RCK2`）、格式版本 `1`、编号数 N、字符串数 S、对象数、脚本列表数、类数 |
| 字符串表 | `2` String，S 条 | 字节长度、字节（每字 4 个，低字节在前，最后一个字用 0 补齐） |
| 条目 | `3`–`10`，N 条，第 i 条就是编号 i | 见下表 |
| 对象 | `11` Object | `CK_ID`（递增，非 0）、类、“就是所属对象”的局部参数的类型（GUID） |
| 脚本列表 | `12` Scripts | 对象 `CK_ID`（递增）、列表 |
| 类 | `13` Class | 类编号（递增，不超过 `0xFFFF`；超过时 `encode` 拒绝）、父类编号 |

条目记录（每条的第一个字段都是代号；除原型导入外，接着是 `CKObject` 的三项：名字、`object_id`、对象标志）：

| 种类 | 记录 | 其余字段，按顺序 |
|---|---|---|
| `3` | 行为 | 种类（0 图、1 函数块）、行为标志（程序位）、优先级、兼容类、所属对象 `CK_ID`、父图、目标参数、报出的原型、绑定、执行函数（原型引用 + 宿主编号）、回调（同上）、结构版本号；列表：输入 IO、输出 IO、输入参数、输出参数、局部参数、子行为、链接、参数运算 |
| `4` | IO | 所属行为；列表：从它出发的链接 |
| `5` | 链接 | 起点 IO、终点 IO、初始延迟 |
| `6` | 输入参数 | 类型、所属者、来源（共享与否看对象标志的共享位） |
| `7` | 输出 / 局部参数 | 类别（0 输出、1 局部）、类型、所属者；列表：去向 |
| `8` | 参数运算 | 运算 GUID、输入 1、输入 2、输出、所属行为 |
| `9` | 原型导入 | GUID、版本（同一个 GUID 和版本只能有一条） |
| `10` | 释放了的编号 | 代号、它在空闲表里的位置（0 起；空闲表的最后一个最先被重用） |

图和函数块用同一种记录，两边的字段都写：`UseGraph` / `UseFunction` 会清掉另一边，但底层访问能在那里留下值，编码要一字不丢。

**一个模块只有一种编码**：条目按编号排；字符串表按“按编号走条目时第一次用到”的顺序，不重复、没有不用的；对象、脚本列表、类按键递增；补齐字节为 0。解码时逐条检查边界、取值和个数（不按没检查过的个数分配内存），同时检查上面这些次序，读到的不是这唯一的编码就失败，不用再编码一遍来比。所以解得出来的字流一定是它那个模块的唯一编码，文件的哈希就是模块的哈希。失败都是返回值，不抛异常。

### 5.3 哈希

模块的哈希是它的编码按小端字节算的 64 位 FNV-1a（偏移基数 `0xcbf29ce484222325`，乘数 `0x100000001b3`）。同一个模块在各平台、各次运行得到同一个值；`codec_test` 钉了一个固定模块的值，CI 在 MSVC、GCC、Clang 上各跑一遍。

它覆盖编码里的一切，所以**和编号、代号、结构版本号有关**：两个图一样、编辑历史不同的模块哈希不同。设计文档里“编译单元按结构哈希去重”要的是每个根脚本、和编号无关、不含名字和对象引用的结构哈希，那是另一个东西，还没做。

### 5.4 文本转储

只要求能输出，没有解析器。按编号逐条列出（不嵌套：`AddSubBehavior` 不把子行为从原来的父图列表里拿掉，一个行为可以出现在几个列表里，甚至自己的列表里，嵌套着列会停不下来），然后是对象、脚本列表、加进来的类，例如（`codec_test` 的模块，节选）：

```
module numbers=32 free=[%30 %29]
%0 graph "Timer" id=0 oflags=0x00000040 flags=0x00004000 priority=0 class=19 owner=12 version=5 parent=- target=-
    inputs=[%1] outputs=[%2 %31] pins=[%3] pouts=[] locals=[%4]
    children=[%13 %6] links=[%23 %24] operations=[%19]
    prototype=- binding=- function=- callback=-
%1 io "In" id=0 oflags=0x10000040 owner=%0 links=[%23]
%4 local "verifyTime" id=102 oflags=0x00000040 type={0x47884c3f,0x432c2c20} owner=%0
%5 prototype {0x1a2b3c4d,0x00000001} version=0x00000001
%6 function "Op \xb2\xe2" id=101 oflags=0x00000040 flags=0x00008008 priority=-5 class=19 owner=12 version=0 parent=%0 target=-
    inputs=[%7] outputs=[%8] pins=[%9 %10] pouts=[%11] locals=[]
    children=[] links=[] operations=[]
    prototype=%5 binding=%5 function=%5 callback=%5+host:9
%13 function "Test" id=0 oflags=0x00000040 flags=0x00008008 priority=0 class=19 owner=12 version=0 parent=%0 target=%25
    inputs=[%14] outputs=[%15 %16 %29!g1] pins=[%17 %18] pouts=[] locals=[]
    children=[] links=[] operations=[]
    prototype=%12 binding=- function=host:7 callback=-
%18 pin "B" id=0 oflags=0x04000040 type={0x47884c3f,0x432c2c20} owner=%13 shares=%3
%22 pout "Pout 0" id=0 oflags=0x008000c0 type={0x47884c3f,0x432c2c20} owner=%19 destinations=[]
%24 link null id=0 oflags=0x00000040 start=%16 end=%7 delay=-3
%29 free gen=2
%31 io "" gen=2 id=0 oflags=0x00000040 owner=- links=[]
object 12 class=33 this={0x5b8a05d5,0x31ea28d4}
scripts 12 list=[%0 %28]
class 60 parent=19
```

- `%n` 是活着的条目；`%n!gG` 是失效把手（G 是它的代号）；`-` 是空。代号不是 1 时写 `gen=`。
- 名字 `null` 是 NULL；引号里，可打印 ASCII 以外的字节写成 `\xHH`（CK 的名字是游戏代码页的字节，不一定是 UTF-8）。
- 输入参数的来源写 `source=`，共享另一个输入参数的来源时写 `shares=`。
- 输出参数总写 `destinations=`；局部参数在 CK 里没有去向，只有底层操作放进去时才写。
- `reck2-dump` 在最后加一行 `hash` 和十六进制的哈希。

## 6. 编辑操作

每个操作只改程序，不改状态（新建的条目按 CK 的规则得到初始状态）。

```
行为    block.add / block.remove          子行为进出一张图（带位置）
        block.set_parent                  只换父图，不动列表和所属对象
        block.reorder                     子行为在同一优先级里换位置
        block.init                        按原型建好 IO 和参数
        block.set_kind                    图 / 函数块
        block.set_kernel                  执行函数、回调、绑定
        block.set_meta                    类型、版本、原型 GUID、兼容类、可指定目标
        block.set_target                  目标参数
        block.set_priority                优先级
        block.set_flags                   行为标志字的程序位（S3 加上）
IO      io.add / io.remove / io.replace / io.set_type
        io.reorder                        从一个端口出去的链接换次序
链接    link.add / link.remove / link.set_ends / link.set_delay
        link.set_flags                    链接对象标志的程序位（S3 加上）
参数    param.add / param.remove / param.replace / param.export
        param.set_type / param.set_meta
        param.set_source / param.share_source
        param.add_dest / param.remove_dest
运算    op.add / op.remove / op.rebuild
通用    set_owner                         换所属对象或所属行为
生命周期
        create / destroy                  新建、销毁条目
        script.attach / script.detach     把一个行为挂成某个对象的根脚本 / 摘下来
        copy                              复制一组条目
```

实现在 `include/reck2/program/edit.hpp`：**每个函数对应 CK 的一个方法**，注释里写着是哪个；表里同一个操作名下常有几个函数（比如 `io.remove` 有只摘下的 `remove_io` 和摘下再销毁的 `delete_io`，对应 `RemoveInput` 和 `DeleteInput`）。CK 自己的拒绝照样拒绝，包括 `AddDestination` 的空、“就是所属对象”、成环、重复，`ShareSourceWith` 的成环和 1024 层上限，`SetInBehaviorIO` / `SetOutBehaviorIO` 的空端点，`ReplaceInputParameter` 的空（`ReplaceInput` 却收空），`AddSubBehavior` 的“加自己”和兼容类。

**程序里没有、由调用者给的东西**（S3 定下）：
- 类的继承关系：每个模块一张类表（`ClassHierarchy`），默认是 CK2 和 CK2_3D 的类（按 CK2 头文件里的类声明；`CKDefines.h` 的缩进把 `CK3dEntity`、`CKPlace` 放错了层），插件注册的类用 `add` 补进来。
- 拥有脚本的世界对象：世界向模块声明（`declare_object`），给出它的类和“就是所属对象”的局部参数对它该取的类型（`ClassIDToType` 的结果，取不到时是 `CKPGUID_BEOBJECT`）。没声明的 `CK_ID` 当作没有对象，和 `CKContext::GetObject` 返回空一样。对象的脚本列表在模块里，因为它的顺序就是执行顺序。
- 原型的内容：`PrototypeDesc`（名字、标志、适用类、有没有函数和回调、IO 和参数的描述）。
- 参数类型之间的兼容（`IsDerivedFrom` 和类型的类）和类型 GUID 是否注册：调用者在调用前检查；编辑层不检查。
- 行为回调（`SetOwner` 里的 ATTACH / DETACH、删除和复制时的回调）由解释器调；回调拒绝时 CK 的回滚不在这里表示。
- 参数的值（原型给的初值、`SetType` 重置的值、“就是所属对象”局部参数里存的 `CK_ID`）是状态，见 §8.1：初值由调用者给，“就是所属对象”的值建状态时写上；`SetType` 重置值、`SetOwner` / `SetAsMyselfParameter` 改写“就是所属对象”的值由状态库那一侧带状态规则的编辑做（`state/edits.hpp`，§8.1）。

**生命周期的确切定义**（S3 定下）：
- **新建**：`Module::new_*` 照 `CKContext::CreateObject` 建一个游离的条目（不属于谁，不在任何列表里）；`set_object_id` 记下世界给的 `CK_ID`。会建条目的复合接口（`CreateInput`、`InitFromPrototype`、`UseTarget`、`Reconstruct` ……）按 CK 的建立顺序把新条目放进列表，世界照这个顺序给编号。
- **销毁**：`dependencies` 给出 CK 销毁（或复制）时连带的条目，就是各类 `PrepareDependencies` 的闭包，按 CK 第一次走到它们的顺序（行为：目标参数、输入、输出、链接、子行为、参数运算、输入参数、输出参数、局部参数；参数运算：两个输入、输出；静态条目挂在动态条目下面时不连带）。CK 随后按 `CK_ID` 哈希表的遍历顺序处理这一组，这个顺序只有世界能复现，所以 `destroy` 收调用者排好的整组。`destroy` 照 `CKObjectManager::DeleteObjects`：先把整组标成要删；不是 `CK_DESTROY_NONOTIFY` 时，每个输入参数丢掉要删的来源（共享位不动），每个输出参数丢掉要删的去向；再逐个做各类的 `PreDelete`（所属者也要删时不动它）；最后全部释放。几个容易想错的地方：IO 和它的所属行为一起删时，图里连到它的链接**不会**断开端点（悬空）；输出参数只有在一个不删的脚本里才从列表里拿掉；链接从起点 IO 所属行为的链接列表里拿掉，那未必是装着它的图。
- **挂成根脚本 / 摘下**：`CKBeObject::AddScript` / `RemoveScript` / `RemoveAllScripts`。挂上：拒绝重复和不兼容的类，换所属对象（整棵子树），追加后稳定排序；摘下：所属对象清空，列表空了就去掉。场景是世界的事。
- **复制**：`CKDependenciesContext::Copy` 对程序条目的部分。调用者给出要复制的条目和每个副本的 `CK_ID`，按 CK 哈希表的顺序。先按顺序逐个建副本并照各类的 `Copy` 抄字段（对象标志只抄“可见”“层级隐藏”两位，再加各类自己的掩码），再按顺序逐个重映射：指向复制组内条目的引用换成副本，指向组外的保持原样（CK 的 `Remap` 就是这样）；世界对象的映射（所属对象）由调用者给。副本链接按重映射的顺序追加到起点 IO 的列表里，起点可以是组外的原 IO；行为的局部参数，复制了没复制的，都交给副本所属。名字照抄，名字去重和对象脚本列表的复制是世界的事。输出参数的副本照 `CKParameterOut::Copy` 用 `AddDestination(param, TRUE)` 重新加去向，丢掉“就是所属对象”的局部参数和重复的；它同时丢掉类型不兼容的去向（`Load` 用 `CheckType` FALSE 加、`SetType` 之后都可能有），这一条要参数类型的知识，编辑层不做，复制时调用者也没有机会检查，是已知的缺口。副本在重映射之前还带着源条目的所属，建副本这一步不给源条目的根加版本号；交给副本的局部参数不在复制组里时，它原来的根加一。

- **一批操作可以一起提交**，所在的根脚本的版本号只加一次。BML+ 的“编辑 + 提交”接口对应一批；单个 CK 接口调用就是只有一个操作的一批。
- **程序允许处在没搭完的状态**。CK 的图是一步一步搭出来的（先建行为，再加 IO，再连线），中间状态必须能表示。所以结构校验不在每次编辑时做，在编译前做；0 档对任何 CK 自己能执行的图都照样执行。
- **编辑和状态的关系**照 CK，按 Ballanced 现在的行为逐条定下来（第二轮 H2，§8.1 的“编辑之后的状态”）：新建的条目在下一次 `Store::sync` 得到初始状态，释放的条目的状态跟着去掉；改到已有条目状态的编辑在 `include/reck2/state/edits.hpp`，每个函数是 CK 的一个方法，先做 `edit.hpp` 的程序编辑，再做同一个方法对状态的改动。

## 7. 和 CK 接口的对应

脚本这一侧 8 个类自己声明的公开方法共 227 个，逐个归类（[`ck-api-map.tsv`](ck-api-map.tsv)，由 `experiments/scripts/api_methods.py` 抽取、`api_map.py` 归类）：

```
改程序（编辑操作）                 77
读程序（把手、数量、常量）           64
写状态                           26
读状态                           25
交出指向状态库的裸指针               9
执行代码（块函数、回调、求值）        7
程序位和状态位混在一起（标志字）       7
其它（编辑器数据、类型转换、报错）     12
```

后来表扩成脚本一侧十一个类的全部公开成员（463 行）加上用到的世界接口；`sdk/check/members.py` 检查表、另一份实现的头文件和 `sdk/ck` 三者一致。

第二轮从 H3 起，实现一个不在这 227 行里的成员时，在表末尾加它的一行（种类和去向填好）。H3 加了 35 行：声明块用的 `CKObjectDeclaration`、`CKBehaviorPrototype` 的成员和两个 `Create*` 函数，种类是新的 `decl`（块描述自己，进声明和原型，不进程序）；context 的创建和关闭、把手的构造、`GetClassID`、`CKStrdup` / `CKDeletePointer`，种类 `other`。只连到 `FatalStubs` 的成员不加行。构造函数只列三个把手类的，析构函数不列（`CKContext`、声明、原型和描述记录的构造、析构跟着它们的创建函数和类走，不单独成行）。自由函数第一列写 `(global)`。H4 加了 `CKBehaviorPrototype::GetFunction` 一行，并在原有的 `ActivateInput`、`ActivateOutput`、`GetInputParameterValue` 三行的去向后注明把手层的实现。上面的分类数字只数原来的 227 行。

S3 核表时改了 7 行：`CKBehaviorIO::SetOldFlags` / `GetOldFlags` 和 `CKBehaviorLink::SetFlags` / `GetFlags` 从“写状态 / 读状态”改成“混在一起”（前者写 IO 的方向位，`CKBehaviorIO.cpp:138-143`；后者清掉链接掩码的两位再把整个参数或进去，`CKBehaviorLink.h:105-109`；两者都会改到程序位）；`CKParameter::MessageDeleteAfterUse` 从“其它”改成“写状态”（它只写用后删除位，§2 已把这一位算作状态）；`CKBehavior::SetFlags` / `ModifyFlags` 的去向写成 `block.set_flags`。其余 77 个编辑类接口的去向和实现一致。

第四轮 W1（N2 的规格，[`../impl/n2-world.md`](../impl/n2-world.md)）给 N2 前几个块调用的每个成员加了一行，或在已有的行的去向里写上世界的那一半。范围是计划读者报告里十二个块的调用表（TT Scaleable Proximity、TT Extra、TT Set Dynamic Position、Get Nearest In Group、Box Box Intersection、Physicalize、Key Event、Get Cell、Set Cell、TT_Timer、Switch On Message、2D Text 和它的渲染回调），加上 TT Get Time、TT 工具箱的时间管理器和碰撞管理器的 `BoxBoxIntersection`。和 H3 的规则不同，**这些行写的是计划，不说明已经实现**，有意砍掉的成员也有一行。种类照设计文档 §5 的分类用原有的词：`read` 第 3 类，`write` 第 2 类（会填懒缓存的读也是），`ptr` 第 4 类，带同步回调的 `write+exec`，`ptr+write` 是交出引用又会填懒缓存的读。新行的去向以下面几种写法之一开头；头文件内联（`GetID`、`GetName`、`GetMsgType`……）、只转给另一行的函数（`CKGetObject`、`TypeToClassID`……）和改过的已有行用普通的描述，括号里写步骤：
- `world.<族> (W<n>):` 由那一步实现，族名就是 §8.6 的族名（`obj`、`ent`、`mesh`、`grp`、`arr`、`key`、`ttime`，另有激活账本 `scene` 和每个 VM 的管理器表 `managers`）；第 4 类的行写明钉住的期限。
- `fatal (W<n>):` 那一步给它中止的定义，后面是理由（没有列出的块调用、门挡住的路径、这一轮不做的族）。`fatal (exists):` 是 `src/ck/fatal_stubs.cpp` 里已有的中止，这一轮不动它。
- `not built:` 调用它的块这一轮一直由记录回答（Physicalize、2D Text），reCK2 不提供它。
- 第一列 `(VxMath)` 的行是块和插件单元自己编进去的 VxMath 运算（头文件内联或 VxMath 源码），没有状态，不经世界算术接缝（§8.6）。

几处要注意的：

- **读参数的值可能触发求值。** 来源是参数运算的输出时，`GetValue`、`GetReadDataPtr` 会先算一遍运算并写它的去向。所以这几个“读”接口在这种来源上等于一次执行，次数和顺序都是语义。
- **写值有两种。** 输出参数的 `SetValue`、`CopyValue` 会按顺序传播给去向（局部参数的不传播，§8.3）；`GetWriteDataPtr` 拿指针直接写，不传播。两种都要保留。
- **优先级算程序。** `SetPriority` 会改变调度顺序，优化时对栈顺序做的证明依赖它，所以算一次编辑。
- **`Replace*` 和 `Export*`** 是把已有的 IO 或参数对象换进、挂到别处，对应 `io.replace`、`param.replace`、`param.export`。它们在运行时是否真的被调用，N0 的计数里没有单独看。
- **裸指针 9 个**：参数的读指针和写指针，以及 `CKBehavior` 上按位置取的几个。规则见设计文档 §5。
- **这张表不是全部接口面。** 还缺三类，都还没有归类（N2 前几个块用到的那几个已经有行，见上）：
  - 从 `CKObject` 继承来的：名字的读写、对象编号、`GetObjectFlags` / `ModifyObjectFlags`。**对象标志字是第二个“程序位和状态位混在一起”的字**：IO 的活跃位、输入参数的禁用位和共享位、输出参数的“是运算输出”“是设置”都存在里面。
  - 生命周期：context 上的创建、销毁、复制，`CKBeObject` 上的 `AddScript` / `RemoveScript` / `RemoveAllScripts`，以及各类自己的 `Load` / `Save` / `Copy` / `PreDelete`。创建会分配对象编号，而编号的分配顺序是必须照原样保留的语义。
  - 管理器上和脚本有关的接口（行为管理器、参数管理器的类型和运算注册）。

## 8. 0 档需要的状态

> 0 档是图解释器，现在叫参照解释器（`include/reck2/reference/`）。用户 2026-12-22 定了图在产品里不执行，它只有测试和重放工具链接（设计 §2）。

就是 §2 里所有“状态”字段的总和。它和 Ballanced 现在散在各个对象里的内容一一对应，所以 0 档可以逐次调用和没改的 Ballanced 比（设计文档 §10）。实现在 `include/reck2/state/`（第一轮 S5）。

### 8.1 状态库

- **每个 VM 一个 `Store`，没有全局。** 按条目编号存，每个编号一条记录（第二轮 H2 起；第一轮是每个根脚本一块，按走法摆放，程序一改就得重建）。整个 `Store` 可以拷贝、用 `==` 比、用 `restore` 原地放回（条目不同——编号、种类、代号、登记的根脚本有一样不同——就拒绝，什么都不改）。`==` 比的是存储本身；和历史无关的比较用 §8.2 的镜像。
- **条目从创建起就有状态，一直留到释放**，和 CK 的状态在对象自己身上一样，一个条目只有一份。模块的编辑操作不认识状态库，所以拥有两者的一方每次编辑之后调 `Store::sync`：这次编辑新建的条目得到初始状态（见下），释放了的条目的状态去掉（编号被重用时代号不同，是新条目），行为、IO、链接三种记录里抄自程序的部分全部重填。按条目把手读写（编号加代号，失效的把手读不到）。
- **走法只决定镜像的顺序**（§8.2）。读状态的接口（调度器、值模块、镜像用的那些）看得到每个活着的条目的状态，不管它在不在某个根脚本的走法里（第二轮 H2b 起；H2b 之前只看得到登记过的根脚本的走法走到的条目，调度器把别的当成没有状态跳过，见 §9）。所以调度能碰到、却不在任何走法里的条目（`RemoveSubBehaviorLink` 留在起点 IO 列表里的链接；`RemoveSubBehavior(int)` 把一个行为从子行为列表拿掉后，走法里的链接指向的它的 IO 和它自己；以及从这些链接再走到的 IO 和行为）照 CK 被触发、被执行；只有走法里的条目进镜像。读起来没有状态的只剩：空把手、失效把手、种类不对的把手（解码按文件原样保留引用，列表里可以出现别的种类的条目），和上一次 `sync` 之后才建的条目。登记根脚本（`Store::add_script`）现在只决定能不能取它的镜像；一个登记过的根脚本一直登记着，直到它的条目被释放。
- **记录之间的地址**（2026-12-22）：调度器要顺着走的都在记录里，和 CK 的对象互相存指针一样：图的链接和子行为、行为的输出、IO 的主人和从它出发的链接、链接的两端，加上链接的初始延迟和 IO 的方向。只有 `sync` 填它们；改了程序没有 `sync`，调度器走的就还是上一次的程序（调用者的错）。失效的把手填空，在列表里就不列。它们不是状态：拷贝出来的 `Store` 在 `sync` 之前没有，`==` 和 `restore` 不看不动。
- **地址**（第二轮 H2）：一个参数的值只在它的大小变了或条目释放时换地址；建别的条目、登记根脚本、`sync`、同样大小的写和 `restore` 都不动它，因为同样大小的字节原地写（值的字节在记录自己的缓冲区里，记录挪了缓冲区也跟着走，所以这一条不靠记录不动）。别的状态记录也一直在原地，直到条目释放：记录按种类放在 `program::Pool` 里，挪不动，释放的位置留给以后的条目。模块里的条目同样（`Module` 按种类放在 `StableVector` 里），所以条目名字的字符只在名字被重新设置时换地址，和 CK 的 `m_Name` 只在 `SetName` 时换一样。积木块可以跨调用留着这样的指针（Calculator 把输入参数的指针存在自己的堆结构里）。`state_test` 用短名字、小的值和两条记录（一个链接、一个 IO）断言这些地址。
- **存什么**（§2 的状态字段）：
  - 行为：行为标志的状态位（`behavior_flags::StateMask`）；图另有延迟链接表 `m_Links`（有序）和迭代栈（栈里的条目，个数就是 `m_BehaviorIteratorIndex`，最后一个是栈顶）。
  - IO：对象标志的状态位（活跃）。
  - 链接：倒数计数 `m_ActivationDelay`（16 位有符号）、`m_OldFlags`（`IN_DELAYED_LIST` = 1，`TRIGGERED_THIS_FRAME` = 2，`CKBehaviorLink.h`）、对象标志的状态位（`ACTIVATEDLASTFRAME`）。
  - 输入参数（包括目标参数和参数运算的两个输入）：对象标志的状态位（禁用）。
  - 参数运算：绑定（第二轮 H8，`state::OperationState`）：`CKParameterOperation::Update` 查到的函数在类型登记表里的编号（0 是没有，新条目就是 0）和是否把两个输入对调。不进镜像（CK 不存进文件）。
  - 输出参数、局部参数、参数运算的输出：对象标志的状态位（禁用、用后删除）和值。值就是 CK 的 `m_Buffer` 里的 `m_Size` 个字节，按 CK 的字节布局；指针类型和原始缓冲区类型也只存这些字节，不解释（快照怎么处理它们见 §9）。
  - **不存** `m_LastExecutionTime`：只用于性能统计，取决于时钟。
- **初始状态**（`Store::sync` 给新条目的）：
  - 状态位全清（`CKObject::CKObject` 只设“可见”，`CKBehavior::CKBehavior` 只设程序位）；图没有在途的链接，迭代栈是空的；链接的倒数计数是 1、`m_OldFlags` 是 0，这是 `CKBehaviorLink` 构造函数留下的值（`CKBehaviorLink.cpp`），和初始延迟无关；从文件加载的链接两个值都来自文件（`Load`），由调用者写进去。
  - 参数值由调用者给（`ParamInit`：每个参数的字节）。参数类型表不在这一层；用类型登记表时，`TypeRegistry::initial_value` 给出的就是一个合用的初值（§8.3）。不给时值是空的，和参数管理器不认识的类型一样（`CKParameter::CKParameter`：`m_Size` 为 0，没有缓冲区）。
  - 新条目出现时就带着“就是所属对象”位的局部参数（`ParamThis`，只看局部参数：输出参数上这一位只是个标志，值不动）是加载来的：`CKParameterLocal::Load` 调 `SetAsMyselfParameter(TRUE)`，所以它在前 4 个字节写上所属对象的 `CK_ID`（小端），只在值至少 4 个字节时写；所属者不是行为、或对象没有声明（`CKContext::GetObject` 给空）时写 0。
- **写值**：`set_value_raw` 是原始一层：换掉整个值，不传播，任何大小都收（空的就把值清空）；同样大小的原地写。`value_mut` 给出原地写的原始字节（没有状态和值为空都给空，用 `value` 区分）。CK 在这上面的规则归值模块（§8.3）：`CKParameter::SetValue` 只在新大小大于 0 且和原来不同时重新分配（`CKParameter.cpp`）；“就是所属对象”的局部参数拒绝 `GetWriteDataPtr`、`SetValue`、`CopyValue`、`SetStringValue`（`CKParameterLocal.cpp`）。
- **编辑之后的状态**（第二轮 H2；`include/reck2/state/edits.hpp`，每条规则一个 `Store` 上的具名函数，带出处）。编辑后新建和释放的条目由 `sync` 管，改到已有条目状态的有这几条：
  - `AddSubBehaviorLink` 成功时清掉链接的 `IN_DELAYED_LIST`，在 `AddIfNotHere` 之前，所以链接已经在图里也清（`CKBehavior.cpp`）。
  - `RemoveSubBehaviorLink`（按位置和按链接两种）把链接也从图的延迟链接表 `m_Links` 里拿掉，只拿第一处（`XArray::Remove`）；链接的 `IN_DELAYED_LIST` 留着，等它再被 `AddSubBehaviorLink` 加回来时清掉。
  - 销毁一条在途的链接：`CKBehaviorLink::PreDelete` 把它从起点 IO 的列表和起点 IO 所属行为的链接列表里拿掉，不动 `m_Links`，CK 留下一个悬空指针。这里留下一个失效的把手，调度器在那张图下一次 `CheckBehaviorActivity` 时丢掉它，别的什么都不做。
  - `CKParameter::SetType` / `SetGUID`：新类型没登记或就是原来的类型时什么都不变（程序也不变）；原来的类型登记了、两个类型一个派生自另一个（`DerivationMask` 两个方向）、而且原来的类型的类是 0 或是新类型的类的子类（`CKIsChildClassOf`）时只换类型，值留着；否则（原来的类型没登记也算）值换成新类型的初值。决定在 `TypeRegistry::retype`（§8.3）。
  - `CKParameterIn::SetType` / `SetGUID` 带 `UpdateSource`：沿共享的输入参数走到父图的局部参数（`program::type_walk`，照 `CKParameterIn.cpp` 的 `SetType`），输入参数直接换类型，那个局部参数照上一条 `CKParameter::SetType` 的规则换类型、留值或重置（`state::set_param_in_type`，第二轮 H7）。
  - “就是所属对象”的局部参数：`SetAsMyselfParameter(TRUE)` 先 `SetType` 到所属对象的类型（值可能按上一条重置），再写 `CK_ID`；`CKParameterLocal::SetOwner` 每次都这样做，所属者没变也做；`CKBehavior::SetOwner` 只对所属对象真变了的那些行为（沿子图往下）调它们局部参数的 `SetOwner`。
  - `reconstruct_operation` / `update_operation`（`CKParameterOperation::Reconstruct` / `Update`）：CK 在这里重新绑定运算函数（§8.3）；编辑层不认识类型登记表，所以由编辑的一方在它们之后调 `Values::bind`（第二轮 H8；对照重放在运算的条目第一次出现时调）。
  - 还没有状态规则的编辑（状态照旧，CK 会改；按 `edit.cpp` 里每个改参数类型、改行为或局部参数所属者的调用数出来的）：`AddSubBehavior`、`AddLocalParameter`、`AddScript`、`RemoveScript`、`SetSubBehaviorOwner`、复制都会走到 `CKParameterLocal::SetOwner` 而不改写“就是所属对象”的值；`UseFunction` 删掉图数据（延迟链接表、迭代栈）；复制带着状态（`CKBehaviorLink::Copy` 抄倒数计数和去掉 `IN_DELAYED_LIST` 的旧标志；参数抄值；`CKBehavior::Copy` 抄去掉 `RESERVED0` 和 `EXECUTEDLASTFRAME` 的行为标志，所以 `ACTIVE`、`WAITSFORMESSAGE` 跟着走，图还拷贝整个 `BehaviorGraphData`，即延迟链接表、迭代栈和它的下标；`CKBehaviorIO::Copy` 抄 `CK_OBJECT_IOMASK`，里面有活跃位；`CKParameter::Copy` 和 `CKParameterIn::Copy` 抄 `CK_OBJECT_PARAMMASK`，里面有禁用位，参数上还有“用后删除”位）。
  - 一处不同：“就是所属对象”要的类型登记表里没有时，CK 的 `SetType` 直接返回、类型不变，这里的程序编辑照样换上新类型（`edit.cpp` 的 `myself_type`）；值两边一样：不重置，再写上 `CK_ID`。CK 里这个类型来自 `ClassIDToType`（只给登记过的类型）或是 `CKPGUID_BEOBJECT`。

### 8.2 图状态镜像

按固定的顺序把一个根脚本的状态逐项列出来，每项一个值（`include/reck2/state/mirror.hpp`）。它是和 Ballanced 对照的共同语言：Ballanced 里的导出器（第一轮 S8，`tools/oracle/CKDiagOracle.cpp`，文件格式见 [`oracle-trace.md`](oracle-trace.md)）照同样的顺序列出同样的项，两边逐项比。

**顺序。** 从根脚本开始，对每个行为依次列：

1. 行为标志（种类 0）；
2. 每个输入 IO（种类 1）、每个输出 IO（种类 2），按列表顺序；
3. 每个局部参数（种类 3）、每个输出参数（种类 4）；
4. 每个输入参数（种类 8）；目标参数的把手不空时再列它（种类 9），把手失效时也列，值为空（CK：`m_InputTargetParam` 不为 0，`GetObject` 给空）；

是图（种类字段为“图”，CK 里就是有 `m_GraphData`）的再列：

5. 每个链接（种类 5），按图的链接列表；
6. 图的簿记一项（种类 7）；
7. 每个参数运算三项：它的输出（种类 6）、两个输入（种类 10）；
8. 然后按子行为列表的顺序，对每个子行为递归做 1–8。

- 种类 0–7 和 N0 普查的走法（`experiments/scripts/apply_n0_census.py` 的 `CKBehavior::DiagItems`）一样，顺序也一样。种类 8–10 是这里加的：输入参数的禁用位是状态（§2），积木块执行时会写（`EditString.cpp:771`），普查没有列它。
- **每个行为只走一次**：根脚本算已经走到；子行为列表里遇到已经走到的行为（包括图自己）就跳过。一个行为可以在几个子行为列表里，甚至在自己的列表里，这样走一定停得下来，而且是线性的。普查只跳过图自己，遇到更长的环会停不下来。
- **函数块不列图的部分**，即使程序里那些列表不空（底层访问能在那里留下东西，§5.2）。
- **空槽和失效把手照样占一项**，值为空（零个字节），所以后面的项位置不变；子行为列表里的空槽和失效把手不占项（不递归，普查也是跳过）。一个参数运算失效时仍占三项，都为空。

**每项的值**（字节串，多字节数一律小端）。有状态的条目的值至少 4 个字节，所以空值只表示“这个位置没有有状态的条目”：

| 种类 | 值 |
|---|---|
| 0 行为标志 | u32：行为标志的状态位 |
| 1、2 IO | u32：对象标志的状态位（活跃是 `0x40000000`） |
| 3、4、6 输出 / 局部参数、运算输出 | u32 对象标志的状态位，接着值的全部字节 |
| 8、9、10 输入参数 | u32：对象标志的状态位（禁用是 `0x01000000`） |
| 5 链接 | i16 倒数计数、u32 `m_OldFlags`、u32 对象标志的状态位，共 10 个字节 |
| 7 图的簿记 | u32 延迟链接表的长度，每个链接一个 u32：它在图的链接列表里第一次出现的位置；u32 迭代栈的大小（`m_BehaviorIteratorIndex`），每项一个 u32：它在子行为列表里第一次出现的位置（从栈底到栈顶）。不在列表里时位置写 `0xFFFFFFFF` |

- 值里不出现编号、代号和 `CK_ID`（“就是所属对象”的局部参数的值本身就是一个 `CK_ID`，例外），引用一律写成列表里的位置，所以两边的值能直接比。
- 迭代栈只有循环上限打断时才会在两次执行之间留下东西（`ck-scheduling.md` §2.4），平时是空的。
- **反过来写**：`load_item` 把一项的值写回状态库（第一轮 S9 加的，给重放装入 Ballanced 列出的状态用）。原样写入，不传播，不管 CK 的拒绝；值的长短不对、标志字带了状态位以外的位、簿记项里的位置不在列表里（包括 `0xFFFFFFFF`）、没有状态的位置给了值或者反过来，都拒绝，什么都不改。

### 8.3 参数的值：类型、读、写、求值

实现在 `include/reck2/value/`（第一轮 S6）。每条规则对应 CK 的一个方法，依据是 `ck-scheduling.md` §3 和 Ballanced 的 `CKParameter.cpp`、`CKParameterOut.cpp`、`CKParameterLocal.cpp`、`CKParameterIn.h`、`CKParameterOperation.cpp`、`CKParameterManager.cpp`、`CKCallbackFunctions.cpp`；代码注释里逐个写着。

**类型登记表**（`types.hpp` 的 `TypeRegistry`，每个 VM 一份）：
- 一个类型登记 GUID、`DerivedFrom`、默认大小、复制方式、类（`CKParameterTypeDesc` 里值规则用得到的几项；“是否变长”第二轮 H2 起不再作为单独的一项：状态库不再按它摆放值，值规则也不读它；它作为 `CKPARAMETERTYPE_VARIABLESIZE` 留在下面的标志里，对照重放的大小门读它）。重复的 GUID 拒绝（`RegisterParameterType`）；会让 `DerivedFrom` 成环的也拒绝（CK 的 `IsDerivedFromIntern` 遇到环会无限递归）。类型另记名字和标志（`TypeName`、`dwFlags`，值规则不读，把手层的类型记录和对照轨迹的类型行要）；登记的先后就是 CK 的类型下标（`index_of` 即 `ParameterGuidToType`，没登记的是 -1；没有注销，所以总是取下一个位置）。核心不带 CK 的类型：CK 自己登记的那些（`CKCallbackFunctions.cpp` 的 `CKInitializeParameterTypes`，按它的顺序）由把手层在建 `CKContext` 时登记进这个 VM（第二轮 H5，`src/ck/types.cpp`），插件登记的类型不在里面。
- 新参数的初值是默认大小个 0 字节（`CKParameter` 的构造函数；`CreateDefaultFunction` 不模拟）；没登记的类型初值为空。
- 类型另记它的类（`Cid`，对象类型的 CK 类，别的是 0），给 `SetType` 用：`retype` 照 `CKParameter::SetType` 一步一步决定类型变了时值留着还是重置（§8.1 的“编辑之后的状态”）。`CreateDefaultFunction`、`DeleteFunction` 不模拟，每个类型都当作两者都没有，这正是 CK 走“兼容”那条路的条件之一。
- 派生和兼容照 `IsDerivedFrom` / `IsTypeCompatible`：类型下标相同算兼容，**两个没登记的 GUID 下标都是 -1，也算兼容**；否则沿 `DerivedFrom` 链找，遇到 0、`CKPGUID_NONE` 或没登记的类型停。
- 复制方式就是 `CopyFunction`，按**目标**的类型选：`SetValue`（字符串、缓冲区；没给复制函数也没有存读函数时 CK 默认用它）、`Dword`（前 4 个字节：浮点、整数、布尔、枚举、对象）、`Memcpy`（目标大小的字节：向量、矩阵、颜色）、`Nope`（指针）、`Custom`（调用者给的函数：结构、集合、曲线、依赖、状态块、存读那几种）。CK 给有 `SaveLoadFunction`、没有 `CopyFunction` 的类型默认用存读复制（`RegisterParameterType`：`CK_ParameterCopier_SaveLoad`），登记这样的类型要用 `Custom`。
- 参数运算按运算 GUID 和结果、两个输入的类型登记一个函数（`RegisterOperationFunction`，不单独登记运算类型；把手层的 `CKParameterManager` 自己记运算类型，没登记的类型拒绝，和 CK 一样）。每个登记的函数有一个编号（第二轮 H8），再登记同一组类型时新函数拿下一个编号，旧的留在原来的编号上，所以已经绑定到它的运算照旧调它，和 CK 里运算记下的函数指针一样。宿主还可以登记一个不对应任何运算的函数，自己把运算绑定上去（`add_function`；对照重放的回放运算函数）。查找照 `GetOperationFunction` 逐步做：先查精确的一项，再按 CK 的顺序试七种“换成父类型”的组合（三个都换；两个输入；输入 1 和结果；输入 1；输入 2 和结果；输入 2；结果），每种都是一次完整的递归查找；结果是编号。把手层的 `CKParameterManager::GetOperationFunction` 就是这次查找再换回 CK 的函数指针，所以积木块（Op 的加载回调）和值模块的绑定用的是同一张表、同一种查法。

**读**（`values.hpp` 的 `Values`，作用在一个模块、一个状态库、一个登记表上）：
- 真正的来源（`GetRealSource`）：没有共享位时就是直接来源；有共享位时沿共享链走到第一个没有共享位的输入参数，取它的直接来源。链成环、走到空把手或失效把手时没有来源。
- 读输入参数（`GetReadDataPtr`、`GetValue`）就是带更新地读真正的来源。**只有输出参数、带“是运算输出”位、而且带更新地读时才先求值**（`CKParameterOut` 的重载）；局部参数用 `CKParameter` 的版本，不管更新。不带更新地读给出上次求值留下的字节。
- `GetValue`：值为空时 `NOTINITIALIZED`；缓冲区比值短时这里返回 `INVALIDPARAMETER`（CK 写过界）。

**写**：
- 带传播的写：输出参数的 `SetValue`、`CopyValue` 成功后调 `DataChanged`，按去向列表的顺序对每个去向做 `CopyValue(this, FALSE)`；去向自己是输出参数时接着传下去，所以是深度优先。去向拒绝（“就是所属对象”的局部参数、类型不兼容）就跳过。
- 复制方式是 `SetValue` 的类型，复制时调的是去向自己的 `SetValue`（虚函数）：去向是输出参数时它在复制里传播一次，`CopyValue` 返回前又传播一次。这是 CK 的行为，照做。
- 不传播的写：`GetWriteDataPtr` 给出原地写的字节；局部参数的 `SetValue` 也不传播。
- `SetValue(buf, size)`：`size` 大于 0 且和原来不同才重新分配；否则保持原来的大小，从 `buf` 读那么多字节；`buf` 为空时不复制。值为空又不重新分配时 `NOTINITIALIZED`，不传播。
- `CopyValue(src, update)`：源为空 `INVALIDPARAMETER`；类型不兼容 `INVALIDPARAMETERTYPE`；带更新且源有“是运算输出”位时先求值（CK 看的是这一位，不看源是哪一类）；然后用目标类型的复制方式复制。
- “就是所属对象”的局部参数拒绝 `SetValue`、`CopyValue`、`GetWriteDataPtr`。

**绑定和求值**（`Update` 的查找、`DoOperation`）：
- 绑定（`Values::bind`）照 `Update`：先按（结果、输入 1、输入 2）的类型查，查不到再按（结果、输入 2、输入 1）查，查到了记下对调，调用时把两个输入对调。没有的参数报 `CKPGUID_NONE`，类型没登记的报 0 GUID（`GetGUID` 在 `m_ParamType` 为空时）。绑定由编辑的一方在 CK 调 `Update` 的地方调（加载、`Reconstruct`、不带文件的 `Load`、`RemapDependencies`，§2；`copy()` 复制运算对应的是后一个）；没有绑定过的运算就是没有函数的运算。
- 求值用绑定记下的函数和对调，不再查表。运算的条目不在或者状态库里还没有它的状态（编辑之后还没有 `sync`）时返回 `INVALIDPARAMETER`，什么都不做。
- 没有函数：输入 1 和输出都在时，把输入 1 的真正来源带更新地 `CopyValue` 到输出（成功就传播），返回 `NOTINITIALIZED`。
- 有函数：哪个输入的类型不是 `CKPGUID_NONE` 却没有真正的来源，就不调用、不传播，返回 `NOTINITIALIZED`；否则调用函数，再对输出 `DataChanged`。
- 函数自己读输入（CK 的运算函数读 `GetRealSource()->GetReadDataPtr(TRUE)`），所以运算链递归求值，**读几次就算几次**；没有人读的运算从不执行。

**CK 里没定义、这里定下的**（都写在 `values.hpp` 开头）：
- 没有状态的参数（编辑建了它之后状态库还没有 `sync`；走法之外的参数也有状态，§8.1）：读给空，写返回 `NOTINITIALIZED`，不改这个参数。`CopyValue` 照 CK 的顺序（`IsCompatibleWith`、`Update`、复制函数）先带更新地求值有“是运算输出”位的源，再发现目标没有状态（目标类型没登记时也一样，先求值再返回 `INVALIDPARAMETERTYPE`），所以源的运算照样执行、写它的去向。
- 去向或运算成环：CK 递归到栈溢出。没有环时，同一个参数的 `DataChanged` 不会套在它自己的 `DataChanged` 里面，同一个运算的 `DoOperation` 也不会（`SetValue` 复制方式的第二次传播在第一次之后，不在里面）；所以这里遇到正在进行的同一个参数或运算就什么都不做（`DoOperation` 返回 `NOTINITIALIZED`）。
- 传播途中去向列表被改（复制函数、运算或别的去向的传播加上或拿掉一个去向）：`CKParameterOut::DataChanged` 用迭代器走 `m_Destinations`，那是 `XSArray`，它的 `XInsert` 和 `XRemove` 每次都分配新缓冲区（`XSArray.h`），迭代器随即悬空。这里每一步按位置重新读列表：途中加上的去向会被走到，拿掉一个时后面的前移（`values.cpp` 的 `data_changed`）。
- `Dword`、`Memcpy` 在源比要读的短时 CK 读过界：这里 `Memcpy` 只复制两边都有的字节；`Dword` 任一边不到 4 个字节就不复制。
- `GetValue` 的缓冲区比值短：CK 写过界，这里返回 `INVALIDPARAMETER`。
- 共享链或直接来源是失效把手（CK 删对象时会清掉指向它的引用，碰不到这种情况）：当作没有来源。
- `IsDerivedFrom` 遇到登记了的子类型和没登记的父类型：CK 读 `DerivationMask` 的第 -1 位（`XBitArray::IsSet(-1)` 读 `m_Data[-1]`），这里是“不派生”。
- `SetValue` 换了大小又没给数据时 CK 的新缓冲区没有初始化：这里是 0。
- 目标类型没登记时 CK 的 `CopyValue` 调空的复制函数：这里返回 `INVALIDPARAMETERTYPE`。

### 8.4 0 档：调度器和核函数接口

实现在 `include/reck2/interp/`（第一轮 S7）；走图的四个函数在 `src/reference/graph_interpreter.cpp`。调度规则全文在 `../notes/ck-scheduling.md` §2，每个函数的注释写着它照的是 Ballanced `CKBehavior.cpp` 里的哪个方法。

**解释器**（`interpreter.hpp` 的 `Interpreter`，每个 VM 一个）作用在一个模块、一个状态库、一个类型登记表和一个核函数登记表上，自己只记三样：共享的 `CKBehaviorContext`（帧时长 `DeltaTime`，由调用者每帧设一次，和 `CKBehaviorManager::Execute` 一样；一个给核函数的宿主指针）、循环上限（默认 8000，`CKBehaviorManager` 的 `m_BehaviorMaxIteration`）、行为管理器的“本帧执行过”列表（`m_Behaviors`）。迭代栈和延迟链接表在状态库里（§8.1），所以循环上限打断后留下的栈项和它们的 `RESERVED0` 跨帧保留。

- `execute`：`CKBehavior::Execute`。设 `EXECUTEDLASTFRAME` 并记进列表；按行为标志的 `USEFUNCTION` 分派：函数块调核函数，图做一遍 `CheckIOsActivation`、出栈循环（`FindNextBehaviorsToExecute`）、`CheckBehaviorActivity`。不看 `ACTIVE`：`CKBeObject::ExecuteBehaviors` 只执行活着的脚本，这一检查由调用者做（`is_active`）。返回函数块核函数的返回值；图返回 0 或循环上限的 `CKBR_INFINITELOOP`（`WarnInfiniteLoop` 的控制台消息不输出）。
- 图的分支交给装上的图执行器（`interp::GraphExecutor`）：产品是精简码的驱动 `lean::Driver`，对照时是参照解释器；都没装时返回 `CKBR_GENERICERROR`。深度、“本帧执行过”列表和 `USEFUNCTION` 的分派在这之前，两者共用。下面说的图的做法是参照解释器的，精简码逐项照它（[`lean-code.md`](lean-code.md) §5）。
- `begin_frame`：`CKBehaviorManager::PreProcess`，清掉列表里各行为的 `EXECUTEDLASTFRAME`。
- `activate`、`reset`：`CKBehavior::Activate`（`reset` 为真或整个标志字——程序位和状态位合起来——为 0 时先 `Reset`）和 `CKBehavior::Reset`。
- `request_activation`：`CKScene::ActivateScript` 在当前场景上改的那几个标志位（只对带 `SCRIPT` 位的行为）；`apply_next_frame`：`CKBehaviorManager::Execute` 激活轮对一个脚本做的事，返回它做没做（第二轮 H10b）。对象表、场景描述符、`ACTIVATESCRIPT` / `DEACTIVATESCRIPT` 回调属于世界，不在这里；`CheckBehaviorActivity` 给脚本清场景描述符的 `CK_SCENEOBJECT_ACTIVE` 也不做。
- `reset_execution_time`：`CKBehavior::ResetExecutionTime`，直接清自己和各个子行为的 `EXECUTEDLASTFRAME`，不动“本帧执行过”列表（第二轮 H10b，行为管理器把对象移出列表时调）。

**核函数**（`kernel.hpp`）：`KernelFn` 收一个 `BlockContext`，返回 CK 的 `CK_BEHAVIOR_RETURN` 值；调度器只看第 0 位（`CKBehavior::ExecuteFunction`）。登记表按原型 GUID 加版本登记，或按宿主编号登记（§2 函数块的“执行函数”）。解析的是函数块的“执行函数”这一项，不是报出的原型或绑定：宿主编号不为 0 时用宿主函数（同一个 `Kernel` 里同时有原型引用也是宿主编号优先），否则用原型导入的 GUID 和版本查；查不到就是 CK 里没有函数的块：返回 `CKBR_GENERICERROR`，`ACTIVE` 不动。

**`BlockContext`** 是积木块对自己做的 `CKBehavior` 调用，按位置，返回值照 CK：输入输出 IO 的 `IsInputActive` / `ActivateInput` / `IsOutputActive` / `ActivateOutput`；输入参数的读（`GetInputParameterReadDataPtr`、`GetInputParameterValue`）和禁用位；输出参数的读、写（带传播）、写指针（不传播）和禁用位；局部参数的读、写、写指针。位置越界时照 CK：什么都不做、假、空或 `CKERR_INVALIDPARAMETER`。另给出块的把手、按位置的条目把手、值模块（别的参数操作、`DataChanged`）、解释器本身（同步执行别的脚本，“Call Script”）、帧时长和宿主指针。第二轮 H4 起，把手层里积木块调的同名 `CKBehavior` 成员（`ActivateInput`、`ActivateOutput`、`GetInputParameterValue`）就是在把手对应的条目上建一个 `BlockContext` 做同样的事（`src/ck/behavior.cpp`）；`GetInputParameterValue` 在 CK 里不收缓冲区大小，把手层按值的长度整个拷过去。把手层的 `CKContext::m_BehaviorContext` 是另一份结构，H4 里只写它的 `Behavior`（`reck2::ck::Context::kernel`），帧时长不和这里同步。

**CK 里没定义、这里定下的**（都写在 `interpreter.hpp` 开头）：
- 列表里的失效把手（CK 删对象时会清掉引用），或者编辑建了它之后状态库还没有 `sync` 的条目（调用者的错）：读它的状态位得到全清，写它被丢掉；这样的链接像 CK 的空链接一样被跳过，这样的行为不入栈、不执行。走法之外的条目有状态，照 CK 触发和执行（第二轮 H2b 起，§8.1、§9）。
- `USEFUNCTION` 和种类不一致：有这一位的图按没有函数的块处理（`CKBR_GENERICERROR`，和 CK 一样：图没有 `BehaviorBlockData`）；没有这一位的函数块走图的路径，CK 在那里解引用空的 `m_GraphData`，这里什么都不做。
- `Execute` 嵌套超过 1024 层（子行为成环且停不下来，CK 递归到栈溢出）：更深的那次什么都不做、返回 0。能停下来的重入（经子行为又走到一个正在执行的图，或块同步执行自己所在的脚本）照 CK：里面那次重建共用的迭代栈。
- `Reset` 每次调用对每个行为只做一次（CK 遇到子行为成环会递归到栈溢出；不成环时走到两次结果相同）。
- 迭代栈没有容量，按需增长。CK 的缓冲区 `m_BehaviorIterators` 只在 `CheckIOsActivation` 发现子行为数比它大时重新分配成子行为数那么大（只增不减），`FindNextBehaviorsToExecute` 往里插入时不查边界（都在 `CKBehavior.cpp`）。那次 `CheckIOsActivation` 时已有的子行为因为 `RESERVED0` 每个最多在栈上一次，单靠它们不会超出；之后才加进来的子行为和不在列表里的行为一样算；压进不在子行为列表里的行为（§9 走法之外的条目）让栈比缓冲区深时，CK 写到缓冲区外面，这里照常压栈。
- 核函数不得出错崩溃，也不得抛异常。CK 在 MSVC 上用 `__try`/`__except` 包住块函数、把 SEH 异常变成 `CKBR_OK`（`CKBehavior::ExecuteFunction`），这里不照做。登记表里的空函数算没有函数。

### 8.5 行为管理器（第二轮 H10b）

实现在 `include/reck2/interp/manager.hpp`（`BehaviorManager`，每个 VM 一个，`reck2::vm::Vm::manager`，和解释器放在一起），照 Ballanced 的 `CKBehaviorManager.cpp` 和 `CKBeObject::ExecuteBehaviors`（`../notes/ck-scheduling.md` §1.1–1.3）。它决定一帧里哪些根脚本按什么顺序执行；执行一个脚本还是解释器的 `execute`。

- **对象**是行为对象（`CKBeObject`），按 `CK_ID`；它们是世界对象，不是模块里的条目。管理器只记它读的两样：优先级（`GetPriority`）和脚本列表（`GetScript`），由拥有对象的一方给（`set_priority`、`set_scripts`）。没有记录的对象当作已经不在：CK 的 `ManageObjectsActivity` 跳过 `GetObject` 找不到的项。对象列表（`m_BeObjects`）用 `set_objects` 照 CK 当时的样子装进来，不排序（和结构块里的列表一样）。
- **下一帧计数表**（`m_BeObjectNextFrame`，`XSHashTable<int, CK_ID>`）逐步照做（`NextFrameTable`）：开放寻址，从 `CK_ID & (桶数 - 1)` 线性探测；起始 8 个桶，`Clear` 以来占过的桶到四分之三时翻倍，旧桶按桶序重插；`Clear` 只放空、不缩小；按桶序遍历。所以遍历顺序取决于上下文建立以来的每一次插入。`AddObjectNextFrame` / `RemoveObjectNextFrame` 是“有就加减计数，没有就插入 ±1”。`Remove`（`SequenceDeleted`）没有调用者，没做，删除标记也就不会出现。
- `begin_frame`：`PreProcess`，就是解释器的 `begin_frame`。
- `begin_pass(帧时长)`：`Execute` 到执行循环之前。帧时长写进共享的行为上下文；`ManageObjectsActivity`：按表的顺序，计数为负的对象先 `CKBeObject::ResetExecutionTime`（它每个脚本的 `reset_execution_time`）再保持顺序移出列表，为正的不在列表里就追加；清表；追加过就按优先级降序排（比较是 `BeObjectPrioritySort` 的 `obj2->GetPriority() - obj1->GetPriority()`，排序是 `XArray::Sort`，即 `ck_qsort`：`RECK2_SORT=original` 时就是 VxMath 的 `XSort`，不稳定）；然后激活轮：每个对象、它的每个脚本（个数每次重读）`apply_next_frame`。返回激活轮处理过的脚本，按处理的顺序。
- `next_script`：执行循环加 `ExecuteBehaviors`，一次一个脚本：返回循环轮到时正活着的下一个脚本，调用者执行它，再来要下一个；一遍结束时什么也不返回。所以按自己的办法执行脚本的调用者（对照重放按记录重放）在同样的时刻走同样的循环。每个对象的脚本个数在循环进入它时取一次（`ExecuteBehaviors`）；一个对象的脚本一个也没返回，循环离开它时给它 `RemoveObjectNextFrame`。
- 没做的（还没有调用者）：`CKBehaviorManager::AddObject`、`RemoveAllObjects`、`CKBeObject::SetPriority` 里的重排、`SequenceDeleted`、角色（`CKCharacter` 的 `ProcessAnimation`，以及角色不被 `RemoveObjectNextFrame`：管理器不知道对象的类）、性能统计。
- **CK 里没定义、这里定下的**：两轮当中脚本列表被改，按位置读（激活轮每次重读个数，执行循环每个对象取一次）；对象列表也按位置读，CK 的迭代器在数组重新分配之后悬空。

### 8.6 世界区（第四轮 N2 的规格，W1）

脚本看得见、又不在程序条目里的状态：世界对象、实体变换、包围盒、组、数组、按键、TT 工具箱的时间。这一节是 [`../impl/n2-world.md`](../impl/n2-world.md) 定下的规则；每条后面的 W 号是实现它的步骤，W1 只有文档。每个成员的去向在 [`ck-api-map.tsv`](ck-api-map.tsv)（§7 说明写法）。依据：钉住的 CK2（`18ad761`）、积木块（`a9eb5d1`）、VxMath（`3c0fff4`）；实体的规则在 Ballanced 的渲染引擎里（`Source/RenderEngine/src/CK3dEntity.cpp`、`CKRenderManager.cpp`；Ballanced `c7e22e0` 里的渲染引擎是它自己的仓库，在 `3e3c2db`），它不是 reCK2 的输入，下面只写文件和函数名，不写行号。

**住在哪。**
- 世界区是 `state::Store` 的成员（`include/reck2/state/world.hpp`），按 `CK_ID` 索引，每个 VM 一份，没有全局。交出去的地址在记录的一生里不动（和 §8.1 参数值同一条地址规则）：W3 的对象行放在按 `CK_ID` 排的 `std::map` 里，节点从不挪动，行也从不删除（“确知没有”只是行里的一位）；W4 的实体记录也一样，交出去的三个矩阵的地址就是记录里的。`Store::restore` 和 `==` 覆盖它；拷贝和 `==` 都是深的、字符串按内容比（W3 的行只有 `std::string`，默认的拷贝和 `==` 就是这样；W5 的数组的字符串单元格里有指向数组自己字符串的字，所以 `state::ArrayRow` 自己写拷贝、赋值和 `==`：拷贝和赋值之后、每次写字符串之后都把字重新指过去，`==` 比字符串不比字）。
- 世界对象不是程序的种类：不进编码、镜像和精简码。脚本条目仍在 `vm::ObjectTable`。
- 这一轮世界对象连同编号都来自轨迹：reCK2 不建、不删世界对象（编号按 CK 的顺序回收不在这一轮）。

**`CK_ID` 的三种状态。** **有**（有对象行）、**确知没有**（轨迹写了它不存在或已删除）、**不知道**（没有记录）。**`CK_ID` 0 不在三种之列：它永远是 NULL，不要记录，从不是“不知道”**：CK 的编号从 1 开始分配，0 号槽从不放对象（`CKObjectManager.cpp` `RegisterObject`、`GetObject`）。没连来源的目标参数、没设的对象参数、对象列里的 0、Nearest 经 `SetOutputParameterObject` 写出的 NULL 都走这条；今天的 `Context::world_object` 对 0 已经给 NULL。`CKContext::GetObject` 先查脚本条目，再查世界区：有就给把手，确知没有给 NULL，不知道是致命错误。CK 只对不存在的对象给 NULL（`CKContext::GetObject` 只转给 `CKObjectManager::GetObject`，后者返回 `m_Objects[id]`），所以“不知道”不能当 NULL：重放的门在调用之前从世界区算出可达的对象，有“不知道”的就不真跑（门原因“世界没记录”）；调用中途的致命只是后备。

**门外的回调读世界（W12 实现）。** 门只管调用。重放在 0 号过之后给编译进来的原型的每个新块发 `CKM_BEHAVIORLOAD`，重建时再发一次，这些不经过门。列出的块里有两个的载入回调碰世界：
- Set Cell：收到 `CKM_BEHAVIORLOAD` / `ATTACH` / `EDITED` 时取 `GetTarget`，不是 NULL 才删掉位置 3 以后的输入参数（`ArraySetElement.cpp` `ArraySetElementCallBack`）。NULL 和有对象的结果不同（一个改程序，一个不改），所以这里“不知道”也不能当 NULL。
- Switch On Message（今天已编进来）：`LOAD` / `ATTACH` 时取 `GetOwner`，不是 NULL 就 `SetAsWaitingForMessages(TRUE)`（`SwitchOnMessage.cpp` `SwitchOnMessageCallBack`，H9 的等消息计数）。

规则：载入回调能读到的对象（Set Cell 的目标：目标参数真来源里的 `CK_ID`，没有目标参数时是所有者；Switch On Message 的所有者）在发载入消息之前必须是“有”或“确知没有”（或 0）。带世界记录的轨迹要保证这一点：这些对象的对象行写在重放发载入消息的那一点之前（见下面 `wobj`，W8 定位置）。仍不满足的块不绑定、不发载入消息，它的调用由记录回答，和 reCK2 没编进来的原型一样。没有世界记录的轨迹上 Set Cell 一律不绑定；Switch On Message 照 H9 不变（所有者是普通的 `CKBeObject` 把手）。别的列出的块（grep 了每个块源码里的 `case CKM_` 和 `SetBehaviorCallbackFct`）：TT_Timer、TT Get Time、Set Dynamic Position、Get Nearest In Group、Box Box 没有回调；Key Event、Get Cell 只处理 `EDITED`，Proximity 只处理 `SETTINGSEDITED`；TT Extra 的 `ATTACH` / `LOAD` 只写自己的局部参数（`Extra.cpp` `ExtraCallBack`）；Physicalize 的 `ATTACH` 和 2D Text 的 `LOAD` 回调属于不编进来的块，收不到载入消息。

**把手。**
- 一个 `CK_ID` 一生只有一个把手，放在 `Context` 里，分配一次、地址不动。理由：TT Extra 跨帧拿着实体的裸指针；渲染引擎的 `RCK3dEntity::GetPosition` 用指针比较 `Ref == m_Parent`。
- 把手的 C++ 类由对象行的类定。带世界记录的轨迹在第一次用到一个 `CK_ID` 之前给出它的对象行；对“不知道”的 `CK_ID` 要把手是致命的，没有普通 `CKBeObject` 的退路。已经有把手的 `CK_ID` 后来来了类不同的对象行：重放报问题，这个 `CK_ID` 不再交给真块。
- 没有世界记录的轨迹（W8 之前的全部）照第二轮 H9 不变：所有者是普通的 `CKBeObject` 把手，需求位里带世界族的块一律由门挡住。“没有世界记录”按世界区数：世界区里一条记录都没有时，不知道的 `CK_ID` 给一个没有行的普通 `CKBeObject` 把手（类是 `CKCID_BEOBJECT`）；有了第一条记录，不知道的就是致命的。H9 的上一帧消息和等消息计数搬进按类建的把手（W3）：投递、`GetOwner`、`GetTarget`、`GetObject` 都经同一张表（`Context::world_object`），所以一个 `CK_ID` 只有一个把手。
- **行的类和名字一旦知道就不再变**（W3）：把手的 C++ 类和 `m_Name` 跟着它们走一生。所以世界区拒绝给一个已有类的行换类或换名字（重放报问题，W11），`restore` 要求每个 `CK_ID` 的类和名字都相同、`CK_ID` 一个不多一个不少，否则什么都不改；“确知没有”留着原来的类和名字。改名（`SetName`）这一轮没有。
- 把手类按行的类定（`Context::handle_class`）：`CKBeObject` 之下、又不在 `CKRenderObject` 之下的类给普通的 `CKBeObject`（`WorldObjectHandle`，W3）；`CKCID_3DENTITY` 和 `CKCID_3DOBJECT` 给实体把手（`EntityHandle`，W4；`CK3dObject.h` 不加虚函数，所以一个类管两个）；`CKCID_GROUP`、`CKCID_DATAARRAY` 给组、数组把手（`GroupHandle`、`ArrayHandle`，W5；没有类从它们派生），它们导出的成员由 reCK2 直接定义在头文件的类上，读写组、数组记录。渲染对象在头文件里是纯虚函数的接口，块经把手调它们，所以只有虚函数全在的类才有把手：`CK2dEntity`、`CK3dEntity` 之下另加虚函数的类（摄像机、灯、角色……）、`CKBeObject` 之外的类都没有。行的类没有把手类时要把手是致命的；一个把手一生是建它时的那个类，后来的行要另一个把手类也是致命的（W4）。
- `write_world_fields`（`src/ck/handles.hpp`）给世界把手保留三样头文件内联要读的字段：`m_ID`、指向对象行字符串的 `m_Name`、`m_ObjectFlags` 的显示位（`CK_OBJECT_VISIBLE`、`CK_OBJECT_HIERACHICALHIDE`）。显示位保留在把手上，所以 `IsHierarchicallyHide`（非虚的内联）和 `IsVisible` 的头文件内联读到的就是对的字；`IsHierarchicallyHide` 在列出的块里也没有调用者。`m_ObjectFlags` 的其余位世界把手不保留，所以读它们的 `CKObject` 内联（`IsDynamic`、`IsToBeDeleted`、`IsUpToDate`、`IsPrivate`、`IsNotToBeSaved`、`IsInterfaceObj`）在世界把手上答不对；编进来的块都不用它们，没有检查拦着，加新块时要看一眼；`CK3dEntity`、`CKRenderObject`、`CKBeObject` 没有读字段的内联成员。世界把手不进 `check_fields`：没有世界记录的轨迹上也有 H9 的所有者把手，算进去会改变今天重放输出里的计数；有行的世界把手的字段在建把手时和每次 `Context::sync` 时写（写世界区的一方之后调它，和编辑模块之后一样）。`IsVisible` 是虚函数，渲染引擎给实体覆盖成 `CKObject::IsVisible() && !IsHiddenByParent()`（`RCK3dEntity::IsVisible`，要走父的隐藏位），所以对实体不是读一个字段；列出的源码里它唯一的调用者是 2D Text 的渲染回调，不编进来。实体把手（W4）把它覆盖成致命，直到有调用者；非实体的世界把手用头文件的内联。其余成员读写世界区；没实现的成员中止，在 `ck-api-map.tsv` 有一行。

**每一族的记录。** 第一列也是轨迹里世界记录的族名（见下面“轨迹里的世界记录”）。

| 族 | 记录 | 步骤 |
|---|---|---|
| `obj` 对象行 | 三种状态之一；“有”的带类号、名字（自己的字符串）、对象标志、脚本数组（有序的脚本 `CK_ID`） | W3 |
| `ent` 实体 | 局部、世界、逆世界三个 `VxMatrix`（16 字节对齐）；可动标志字；父 `CK_ID`、有序的子 `CK_ID`（W4）；W7 加当前网格 `CK_ID`、有没有蒙皮（只读）、局部盒、世界盒（W4 里它们没有读者） | W4、W7 |
| `mesh` 网格 | 局部盒和 `VXMESH_BOUNDINGUPTODATE` 位，按网格 `CK_ID`，**只喂** | W7 |
| `grp` 组 | 有序的成员 `CK_ID`（共同类号和它的有效位不进记录：读它们的 `GetCommonClassID` 这一轮没有调用者，致命） | W5 |
| `arr` 数组 | 每列的 `CK_ARRAYTYPE`；有序的行，每行一段 `CKUINTPTR` 字；键列；排序缓存 `m_Order`、`m_ColumnIndex`；字符串单元格的字符串（列名和参数 GUID 不进记录：这一轮没有成员读它们） | W5 |
| `key` 按键 | 调用前喂进来的键的字节，按键码，**只喂** | W6 |
| `ttime` TT 时间 | TT 工具箱时间管理器的 `m_Timing`、`m_Time`；没喂过时是管理器构造时的值（真、0） | W6 |

行为管理器的状态（§8.5 的对象列表、下一帧计数表）在 W14 搬进世界区，那是第一个需要它可恢复的步骤。

**对象行（W3）。** `GetScript`、`GetScriptCount` 读对象自己的脚本数组（`CKBeObject.cpp` `GetScript` 读 `m_ScriptArray`，不是行为管理器的表）。`GetName` 指向行里的字符串，行在它就在。`CKIsChildClassOf(CKObject*, 类)` 用 VM 的类表，对象的类取自对象行（`GetClassID`）；类是 0 或在类表之外时给 FALSE，这一查在“每个类都是自己的子类”之前（`CKGlobals.cpp` `CKIsChildClassOf`），插件登记的类 VM 的表里没有。`CKIsChildClassOf(类, 类)` 没有 context，W3 也没有调用者，仍是中止。`CKContext::GetObject` 对一个没有把手类的脚本条目（IO、链接）是致命的：CK 给对象，NULL 会说它不存在。`CKBehavior::GetTarget` 没有目标参数时给所有者；有目标参数时取它真来源里的 `CK_ID` 经 `GetObject`，对象不是 `CKParameterManager::TypeToClassID(目标类型)` 的子类就给 NULL（`CKBehavior.cpp` `GetTarget`）。参数取对象的成员（`GetInputParameterObject`、`Get/SetOutputParameterObject`、`Get/SetLocalParameterObject`、`CKParameter::GetValueObject`）：对象参数本来就存 `CK_ID`，只是把它映射成把手。CK 用 `CK_ID id = 0; GetValue(&id)` 读，所以没有值时是 0，短的值填低字节；比 `CK_ID` 宽的值会写出 CK 栈上 4 字节的 `id`，致命（`GetTarget`、`GetInputParameterObject`、`GetOutputParameterObject`）。`SetOutputParameterObject` 用不带大小的 `SetValue(&id)`，它按参数自己的大小从 `&id` 拷，参数比 `CK_ID` 宽时读过界，也致命。局部参数那两个照 BallanceMMO 引擎改动 #21：宽的局部读前 4 字节、写零扩展的 `CK_ID`。

**实体（W4）。** 照渲染引擎的 `RCK3dEntity`。实体把手从 `CK3dEntity` 派生：`CK3dEntity` 只有隐含的默认构造（到 `CKRenderObject()`、`CKBeObject()`；reCK2 的 `CKBeObject()` 不像 CK 那样从进程级的表取 context，把手自己设 context 和 `CK_ID`），它的 83 个纯虚成员照头文件自己的办法再声明一遍（`CK_3DIMPLEMENTATION` 下再包含 `CK3dEntity.h`，和渲染引擎的 `RCK3dEntity.h` 一样），`CKRenderObject` 的 13 个手写；下面列的成员之外全部致命（`fatal_stubs.cpp`）。传播按 `CK_ID` 在记录上做，不经把手；要用的父或子的记录世界区里没有就致命。
- **读。** `GetPosition(p, ref)`：没有参考系给世界矩阵第 3 行；参考系是父（指针比较）给局部矩阵第 3 行；别的参考系致命（CK 走参考系的 `InverseTransform`，会懒填参考系的逆矩阵）。`GetWorldMatrix`、`GetLocalMatrix` 交出 `const` 引用。`GetInverseWorldMatrix`：有效位（`VX_MOVEABLE_INVERSEWORLDMATVALID`）清着时置位并做完整求逆，再交出引用（`RCK3dEntity::GetInverseWorldMatrix`）。`Transform(dst, src)` 不带参考系：世界矩阵乘向量；带参考系的致命（会懒填参考系的逆矩阵，列出的块没有这样调的）。`GetParent`、`GetChildrenCount`、`GetChild(i)`：CK 的 `GetChild` 不查位置（`RCK3dEntity::GetChild` 直接取 `m_Children[pos]`）。**CK 里没定义、这里定下的**：越界致命。
- **写。** `SetPosition(p, ref, keepChildren)`：没有参考系时把 `p` 拷进世界矩阵第 3 行；有参考系时不管是不是父，一律 `ref->Transform(p)` 写进世界矩阵第 3 行；然后 `WorldPositionChanged(keepChildren)`（`RCK3dEntity::SetPosition`）。
- **三个传播函数**（`RCK3dEntity::WorldMatrixChanged`、`LocalMatrixChanged`、`WorldPositionChanged`），照源码一步一步做（`WorldMatrixChanged` 这一轮不写：它的调用者 `SetWorldMatrix` 致命，物理写回以写记录进来；规则留在这里给 N6）：
  1. 清 `UPTODATE`、`WORLDALIGNED`；`WorldMatrixChanged`、`LocalMatrixChanged` 还清逆矩阵有效位，`WorldPositionChanged` 不清。
  2. `HASMOVED` 已置位时清 `RESERVED2`；否则置 `HASMOVED`（CK 同时把实体推进渲染管理器的“动过的实体”表）。
  3. `WorldMatrixChanged`、`WorldPositionChanged`：有父时局部矩阵 = 父的逆世界矩阵 · 世界矩阵（**父的逆矩阵是懒读：它会填父的缓存**），没有父时局部 = 世界。`LocalMatrixChanged`：有父时世界 = 父的世界矩阵 · 局部，没有父时世界 = 局部。
  4. 只在 `WorldPositionChanged`：逆矩阵有效时只补逆矩阵的平移行（`inv[3][j] = -(inv[0][j]·t.x + inv[1][j]·t.y + inv[2][j]·t.z)`，`t` 是世界矩阵第 3 行）。这是状态库这边唯一手抄的浮点式子，运算次序照源码，写在它的出处旁边。
  5. 子按子的次序，跳过带 `VX_MOVEABLE_DONTUPDATEFROMPARENT` 的子（它的子树也就走不到）：`keepChildren` 为真时先懒填自己的逆矩阵，每个子的局部 = 自己的逆世界矩阵 · 子的世界矩阵（不递归）；否则对每个子 `LocalMatrixChanged(FALSE, FALSE)`（递归到整棵子树）。
- **`Show(show)`**（`RCK3dEntity::Show`）：先做 `CKObject::Show`（对象标志清 `VISIBLE` 和 `HIERACHICALHIDE`，`show == CKSHOW` 时置 `VISIBLE`，`show == CKHIERARCHICALHIDE` 时置 `HIERACHICALHIDE`，`CKObject.cpp` `Show`），再写可动标志：清 `HIERARCHICALHIDE`；`show & CKSHOW` 时置 `VISIBLE`，否则清 `VISIBLE`，并且 `show & CKHIERARCHICALHIDE` 时置 `HIERARCHICALHIDE`。通知场景图那一步只属于渲染。（计划写的是“照 `ModifyMoveableFlags` 的同步规则”；Ballanced 的 `Show` 不经 `ModifyMoveableFlags`，直接写两个字，这里照 `Show` 写。）
- **逆矩阵是状态，不是缓存。** 增量补丁和完整求逆是不同的算术；矩阵奇异（`|det| < EPSILON`）时完整求逆给单位阵（VxMatrix.inl 的标量分支，SSE 分支 `VxSIMDInverseAffineMatrix` 同一规则），补丁却写进取负的平移。所以动的那一刻有效位是什么会改变以后的位：逆矩阵和有效位都在记录里，都比较。
- **`HASMOVED` / `RESERVED2` 不建模、不比较。** 传播函数照源码置它们，比较时屏蔽这两位：世界区的 `==`（`state::EntityRow`）不比它们，重放和记录的比较（W11）照同一条。理由：列出的块没有一个读可动标志；这两位由渲染管理器的“动过的实体”表决定，而那张表可以含同一个实体两次（`AddMovedEntity` 不查重，`Load` 经 `SetMoveableFlags` 清 `HASMOVED` 却不把实体移出表），只靠实体标志复现不了。
- **钉住**（第 4 类）：三个矩阵的引用地址在记录的一生里不动，值到实体下一次动之前有效。
- **砍掉的**（这一轮致命，门挡住能挡的路径）：`GetPosition` 的第三个分支、`InverseTransform`、`SetWorldMatrix`、`SetLocalMatrix`、`GetMoveableFlags`、`GetBaryCenter`（Proximity 的重心路径）。

**包围盒（W7）。** `GetBoundingBox(local)` 先做 `UpdateBox`，再交出局部盒或世界盒的引用（第 2 + 4 类，值到下一次更新盒之前有效）。`UpdateBox`（`RCK3dEntity::UpdateBox`）：
- `USERBOX` 置位：置 `BOXVALID`，世界盒 = 局部盒经世界矩阵 `TransformFrom`。
- 有网格，而且实体的 `UPTODATE` 清着**或**网格的 `VXMESH_BOUNDINGUPTODATE` 清着：置 `BOXVALID`；局部盒 = 网格的局部盒（有蒙皮时再并上骨骼盒）；世界盒 = `TransformFrom`；置 `UPTODATE`。否则什么都不做。
- 没有网格：世界盒的最小、最大都取世界矩阵的平移，局部盒清零，清 `BOXVALID`。这是拷贝，不是算术。
- 网格行只喂：网格的盒在位清着时是从顶点重算的懒填，reCK2 没有顶点；网格又是共享的。所以走到网格那一支时，网格没有记录、网格的位清着，或者要取盒而实体有蒙皮，`UpdateBox` 都是致命的，不用旧盒子代替。Box Box 只在两个实体各自满足其一时真跑：`USERBOX` 置位；有网格、调用前读里网格位置位、没有蒙皮；没有网格。否则由记录回答（门原因“网格边界没记录”）。层级盒（`GetHierarchicalBox`）、角色、蒙皮由门挡住：层级盒的成员致命，角色没有把手类（要它的把手就致命），蒙皮见上。`GetCurrentMesh` 仍是致命的：编进来的块没有一个调它（唯一的调用者是不编进来的 Physicalize 的 `ATTACH` 回调），门直接读实体记录里的网格 `CK_ID`，所以网格没有把手类。
- 碰撞子集：reCK2 自己的 `CKCollisionManager` 子类只实现 `BoxBoxIntersection` 的一种情形（两个层级标志都是假、两个 `local` 都是真，Box Box 不带层级时就是这样调：两个世界矩阵和 `GetBoundingBox(TRUE)`，再经接缝 `VxIntersect::OBBOBB`；规则照 `Collision/CKCollisionManager_AdvancedIntersectionFunctions.cpp`），别的参数组合和其余成员致命，登记在碰撞管理器的 GUID 下。插件源码没有原样编：整个插件还要属性管理器、关卡和对象管理器的成员才链得上，而用到的只有这一个没有浮点式子的函数。
- **分派表是标量的那一张。** `OBBOBB` 走 VxMath 的分派表；表的初值是标量表（`VxIntersect_BoxBox.cpp` `g_VxIntersectBoxDispatch`），只有 `InitVxMath`、`VxSetSIMDOverride`、`VxSIMDDispatchRebuildAll` 会重建。`InitVxMath` 唯一的调用者是 VxMath 自己的 `DllMain`，它只在没有定义 `VX_LIB` 时编（`VxMath.cpp` 第 964 行）；导出构建把 VxMath 链成静态库（BallanceMMO 的 `cmake/BallancedHeadless.cmake` 设 `VXMATH_BUILD_STATIC` 开、`VXMATH_BUILD_SHARED` 关，`VX_LIB` 来自 VxMath 的 `src/CMakeLists.txt` 第 360 行），导出构建的源码里没有别处调它，后两个函数没有调用者，所以它用标量表。reCK2 同样不调，用同一张。和接缝里的矩阵内联不同：那些走 SSE 分支，由编译期的宏定，不经分派表。

**组（W5）。** `GetObjectCount`、`GetObject(i)`（越界给 NULL，`CKGroup.cpp` `GetObject`；成员经 `Context::world_object` 给把手，确知没有的成员给 NULL）。**组记录里留着确知没有的成员是 reCK2 自己的状态，CK 没有**：删对象时 `CKGroup::CheckPreDeletion` 调 `m_ObjectArray.Check()` 把它去掉（`CKGroup.cpp`、`XObjectArray.cpp` `XObjectPointerArray::Check`），成员数变小，后面的下标前移；reCK2 留着它，`GetObjectCount` 把它算进去，`GetObject` 在它的下标给 NULL。所以这样的记录只对跳过 NULL、又不靠下标的调用者和 CK 一样（Get Nearest In Group），按下标读的（TT Extra 的击中框组）会拿到别的成员：删对象必须带来新的组映像（W8、W10），否则门拒绝这个组（W12、W15）。`GetCommonClassID`（有效位清着时先 `ComputeClassID`：会填缓存的读，第 2 类）列出的块没有一个调用（调它的是几个布局块、Ray Box Intersection 和运算库里读世界的运算），它要 `CKGetCommonParent`，这一轮致命，记录里也不留共同类号。块只经导出的非内联函数碰组的字段，所以内部存 `CK_ID`；把手的 `m_ObjectArray` 留空，`CKGroup` 构造时也不向对象管理器取全局的组编号（`IsInGroup` 用它，致命）。成员次序是语义：Get Nearest In Group 用严格的 `<`，相等时留第一个；成员没有记录时它的 `CKIsChildClassOf` 会把成员悄悄跳过，所以门要求每个成员是“有”或“确知没有”。`IsInGroup` 这一轮致命。

**数组（W5）。**
- 成员：Get Cell 调的 `GetElement`、`GetColumnType` 和 `CKParameter::GetParameterClassID`（类型的 `Cid`，没有类型给 0），Set Cell 调的 `SetElementValueFromParameter`，以及 `SetElementStringValue` 的整数和字符串两条路（列出的块不调它，手写测试用它查符号扩展）。`GetColumnCount`、`GetRowCount`、`GetRow`、`SetElementValue` 列出的块都不调，这一轮致命；`GetRow` 交出的是 `XSArray<CKUINTPTR>` 行对象，记录里没有。（计划 W5 把它们列在把手里；照“没有调用者的不写”去掉。）
- 每个单元格存完整的 `CKUINTPTR` 字（x86 上 4 字节，x64 上 8 字节），从不转换；`GetElement` 交出指进行缓冲的指针（第 4 类：行在它就在，形状不变的 `restore` 不挪它，行的次序在加删行和排序时会动）。
- x64 上整数单元格的高半字有两种写法：`SetElementValue`、`SetElementValueFromParameter` 经 `CKDWORD` 零扩展；`SetElementStringValue` 的整数路径是 `static_cast<CKUINTPTR>(atoi(...))`，符号扩展（`CKDataArray.cpp`）。
- 对象单元格存 `CK_ID`。字符串单元格的字符串由世界区拥有，单元格的字指向它的数据（Get Cell 按 `(char*)*e` 读）；`restore` 之后重新指过去，`==` 按内容比。**NULL 和空串是两种状态**：字是 0 只在 `SetElementValue` 给的值是 NULL、或 `SetElementValueFromParameter` 时参数的字符串长度是 0（类型没有字符串函数，或没有数据）；空串是一个非空指针指向拥有的 `""`（`SetElementValue`、`SetElementStringValue` 都经 `CKStrdup`，它对 `""` 也分配；String 类型的字符串函数 `CKStringStringFunc` 返回 `GetDataSize()`，`""` 是 1；`CKDataArray.cpp`、`CKGlobals.cpp`、`CKCallbackFunctions.cpp`）。Get Cell 把两者当一样，可 `GetElement` 交出的是字本身，所以拷贝、`==`、`restore` 和记录都保留这个区别。参数列由门拒绝：它的单元格是带自己 `CK_ID` 的 `CKParameterOut*`，要 `CK_ID` 分配；成员碰到参数列的单元格是致命的。`SetElementValueFromParameter` 写字符串列要 `CKParameter::GetStringValue`（字符串函数的写出那一半），reCK2 没有，这一轮致命；值短于 4 字节时 CK 读过界，这里致命。`SetElementStringValue` 在键列上要查找（`FindRow`），浮点列用 `atof`，对象列按名字查对象，参数列调参数自己的 `SetStringValue`：都致命；整数照 C 区域设置下的 `atoi` 读；超出范围 C 没有定义，各家运行库不同（MSVC 的 `atoi` 饱和，它的 `sscanf("%d")` 回绕），这里致命。
- `SetElementValue`、`SetElementValueFromParameter` 写排序列时清 `m_Order`；`SetElementStringValue` 不清（`CKDataArray.cpp`）。查找、排序、打乱、列运算这一轮致命：它们用进程级的静态量和 C 运行库的 `rand()`，要先有每个 VM 的家。

**按键和 TT 时间（W6）。**
- 输入管理器：reCK2 自己的 `CKInputManager` 子类只实现 `IsKeyDown`（Key Event 只调它），其余致命。规则照导出构建的输入管理器；导出构建是无头的，用的是 BallanceMMO 的 `null_input_manager`（`BallanceMMOServer/sim/null_managers.cpp` `IsKeyDown`），不是 Ballanced 的 SDL 输入管理器：键码不小于 256 时给 FALSE，不要字节；否则读调用前喂进世界区的这个键的字节，带 `KS_PRESSED`（`CKInputManager.h`）就是按下。**没喂过字节的键是致命的**，不当“松开”，和“不知道”的 `CK_ID` 一样；W12 加 Key Event 的行时，门要先挡下这样的调用。`oStamp` 不是 NULL 也致命：世界区不存时间戳（Key Event 不要它；两个管理器写它的规则还不一样：`null_input_manager` 总写 0，SDL 的只在键按下时写）。按键只喂、不拥有；世界区按键码存字节，`restore` 拿回快照里的那一份。
- TT 时间管理器：钉住的 `TT_Toolbox_RT/TimeManager.h`、`TimeManager.cpp` 原样编，每个 VM 一个，`Context` 建上下文时建它（CK 里是插件在上下文启动时建，`TT_Toolbox_RT.cpp` `CreateTimeManager`）。**唯一的主人是状态库**：`m_Timing`、`m_Time` 存在世界区，初值是管理器构造时的值（真、0），所以没喂过的世界区和 CK 的管理器从同一点开始；`Context::kernel` 在**每个**块函数调用之前把它们写进管理器对象，调用之后读回（只碰它的是 TT_Timer、TT Get Time；它们的行 W12 才加，所以这一步对每个调用都做，W12 可以收窄到这两个块）；`restore`、`==` 只看状态库那份。这两个块都不调别的块，所以嵌套的调用不会把旧值写回去。
- 管理器表每个上下文（也就是每个 VM）一张，在 `reck2::ck::Context` 里，按 GUID 排（头文件里 `CKContext` 的哈希表字段不用）。`RegisterNewManager` 对 NULL 给 `CKERR_INVALIDPARAMETER`；GUID 已在表里时留下先来的、返回 `CKERR_ALREADYPRESENT`。CK 另外把后来的记进不活跃表、重建排序表、按开关调 `OnCKInit`（`CKContext.cpp` `RegisterNewManager`），reCK2 不做。每个管理器建的时候自己登记，和 CK 一样：参数管理器（`CKParameterManager.cpp` 的构造）、TT 时间管理器、输入管理器、碰撞子集（W7；CK 里是碰撞插件在上下文启动时建，`CollisionBehaviors.cpp` `CreateCollisionManager`）；以后还有宿主登记的物理管理器。表不拥有管理器，它们和上下文同生死；`CKBaseManager` 的构造照 `CKBaseManager.cpp`，析构不碰上下文的表。
- `GetManagerByGuid` 查这张表，没有的给 NULL（`CKContext.cpp` `GetManagerByGuid`）。**有一点和 CK 不同**：导出构建的表里还有 reCK2 没有的管理器（CK2 自己的对象、行为、时间、消息、属性、路径管理器，插件的渲染、声音等管理器），问它们时 CK 给管理器，reCK2 给 NULL，块会悄悄走“没有管理器”的分支。所以每加一个块的行，都要照它的源码写明它问哪些管理器，表里没有就由门挡下。只读声明里的 `NeedManager` 不够：TT_Timer、TT Get Time 不声明就问 TT 时间管理器（`Timer.cpp`、`GetTime.cpp`）。
- Ballanced 的输入管理器源码是第五份外部输入（`RECK2_INPUTMANAGER_DIR`，n2-world.md 要用户定的第 8 条），一行都不编：`Parameters.cpp` 登记 Key Event 读的 Keyboard Key 类型，那一行类型和 Key Event 一起来。导出构建的这个类型由 `null_managers.cpp` 登记，GUID、父类型（整数）、大小（4 字节）相同，字符串函数是另一个。

**激活账本（W14）。** 只做 TT Extra 碰到的：`CKContext::GetCurrentScene`；`CKScene::Activate` / `DeActivate` 对脚本走 `ActivateScript`、对行为对象走 `ActivateBeObject`（`CKScene.cpp`），在返回之前对脚本的每个子行为同步调 `ACTIVATESCRIPT` / `DEACTIVATESCRIPT` 回调（W14 实现 `CallSubBehaviorsCallbackFunction`），条件照源码：
- `ActivateScript`：只对 `CKBEHAVIORTYPE_SCRIPT`、只在场景里有它的描述时做事。不是当前场景只改描述的活跃位。当前场景里激活：所有者在当前场景活跃（或是关卡）时 `AddObjectNextFrame(所有者)`，标志加 `ACTIVATENEXTFRAME`（带重置再加 `RESETNEXTFRAME`）、去 `DEACTIVATENEXTFRAME`，这些每次都做；只有描述原来不活跃时才置活跃位并调回调。停用对称：标志加 `DEACTIVATENEXTFRAME`、去另两位，只有原来活跃时才清位并调回调。
- `ActivateBeObject`：只在场景里有它的描述时做事；只在当前场景、而且活跃与否真的变了时才做下面的事，否则只改活跃位。激活：先置位；有脚本（或是角色）时 `AddObjectNextFrame`；**重置**为真**并且**描述带 `CK_SCENEOBJECT_START_RESET` 并且有初始值时 `Load` 初始值；然后每个脚本调回调。停用：先清位；有脚本（或是角色）时 `RemoveObjectNextFrame`；每个脚本调回调。
`CKBehavior::Activate` 对另一个脚本（`breset` 为真或整个标志字为 0 时先 `Reset`）。`ActivateBeObject` 走到 `Load` 那一步这一轮致命（TT Extra 带重置激活的只有脚本，对行为对象只停用，`Extra.cpp`）。

**API 类别。** 设计文档 §5 没列实体、组和查找。世界值的读是第 3 类，写是第 2 类；**会填懒缓存的读**（`GetBoundingBox`、`GetInverseWorldMatrix`、`GetCommonClassID`）也算第 2 类；交出指针或引用的是第 4 类，期限写在各自的行里。

**浮点。**
- 状态库这边的矩阵、包围盒、相交运算都经一个单元，**世界算术接缝**（暂名 `world_math.cpp`）：只按名字调用钉住的 VxMath 函数和内联，用导出构建的编译选项编（不许 FMA，同样的浮点开关）。手抄的式子只有上面那一处逆矩阵平移补丁。
- 接缝不覆盖块和插件单元里编进去的 VxMath 内联（`Vx3DMatrixFromRotation`、`Magnitude`、`VxOBB` 的构造……），也不覆盖 C 运行库的 `powf`、`cosf`、`sinf`：块自己的浮点代码原样和块一起编。以后的 x87 变体要换**所有外来单元**的 VxMath 和这些运行库函数，接缝只保证状态库这边不用再改。用 C 运行库超越函数的块，逐位只对导出构建的那个运行库成立。
- 接缝是 `include/reck2/ck/world_math.hpp` 和 `src/ck/world_math.cpp`；它用的矩阵函数（`Vx3DMultiplyMatrix`、`Vx3DInverseMatrix`、`Vx3DMultiplyMatrixVector` 和它们的 SSE 分支）全是 `VxMatrix.inl` 的头文件内联，盒的变换（`VxBbox::TransformFrom`）和 `VxOBB` 的构造也是；只有 `VxIntersect::OBBOBB` 在 `VxIntersect_BoxBox.cpp` 里，它链接还要另外四个 `VxIntersect_*.cpp`（分派表的重建函数）和 `VxVector.cpp`，都原样编进外来源码库。导出构建（W4 核对过它的 CMake 缓存和编译命令）：VxMath 静态库（`VX_LIB`），`VXMATH_SIMD_LEVEL` AUTO 落到 SSE2、NATIVE；渲染引擎的单元 MSVC x64 RelWithDebInfo（`/O2 /Ob1`），没有 `VX_SIMD_NONE`，所以 `VX_SIMD_SSE` 由 x64 定义，走 SSE 分支。接缝的单元是 `reck2_ck` 的，和它的编译选项相同（GCC、Clang 上 `-ffp-contract=off`）。
- 接缝导出一个编译期常量“这次构建走 SSE 分支”（`VX_SIMD_SSE` 有没有定义，`world_math::sse_branch`；`world_test` 断言 x86-64 构建走它）：标量和 SSE 的求逆算术不逐位相同（`VxMatrix.inl` 两个分支），所以没走 SSE 分支的构建（非 x86、x87）照常编过，但带世界需求位的块在门里挡下（门原因“算术分支不同”），不悄悄出差（常量 W4，门 W11）。

**喂和拥有。** 每一族在重放里的两种检查方式（一个开关）：
- **喂**：调用前读装入状态库，块真跑，它的世界写和归给它的写记录比较。
- **拥有**：状态库自己带着世界状态走，调用前读只用来比较；差了而又没有外面的写可以解释，就是 reCK2 的错。
- **外面的写**（不在任何真调用里的世界写：物理每步经 `SetWorldMatrix` 写回、宿主、仍由记录回答的块）在两种方式下都从写记录装进状态库。物理写回经 `SetWorldMatrix` → `WorldMatrixChanged`，所以那个钩子覆盖它。
- 网格行和按键这一轮只喂。

**跟踪集。** 每个原型一张可达表，列出它的调用能读到的对象，包括取决于数据的：实体参数、目标、所有者、组的全部成员、数组目标和它的对象列单元格里的 `CK_ID`、TT Extra 目标的整棵子树（名字和脚本数组）和击中框组的成员。原型会写的实体再加上它的直接父和整棵子树（传播只读直接父的世界矩阵和逆矩阵）。只有跟踪集里的对象有世界记录和状态库记录；门原因“世界闭包”：要写的实体的直接父或子树不全在状态库里。

**快照。** 每一族扩展 `Store::restore`（原地写，大小不变就不换地址），配一个往返测试。快照的速度、写时复制、BallanceMMO 的切换不在这一轮。TT Extra 的堆表（指针类型局部里的 `SmallBall*`）不进状态库，快照不覆盖它。

**编辑。** 前几个块在轨迹走到的路径上不做结构编辑（不加行、不加成员、不换父）。结构编辑的成员这一轮中止或由门挡住；结构的变化作为外面的写，以映像记录的形式进来。

**轨迹里的世界记录（行种名字，W1 定；字段和次序由 W8 写进 [`oracle-trace.md`](oracle-trace.md)）。** 四种新行，第一个字段都以 `w` 开头（已有的行种没有一个以 `w` 开头，所以“滤掉新行”就是滤掉 `w` 开头的行）：
- `wobj`：对象行。“有”的带类号、名字、对象标志、脚本数组；“确知没有”写 `none`。在第一次用到这个 `CK_ID` 的行之前写（所有者、目标、消息的两端、`s` 行里对象参数的值、世界记录里的对象；W10 起还有对象列单元格的值、组成员，W9 起 TT Extra 目标的子树和击中框组的成员）。载入回调能读到的对象（上面“门外的回调读世界”：Switch On Message 的所有者、Set Cell 的目标）的对象行写在重放发载入消息的那一点之前。
- `wimg <族> <CK_ID>`：映像，这一族的整条记录。一个对象第一次被跟踪时写，载入、删除检查之后也写（结构的变化）。
- `wread <族> <CK_ID>`：调用前读，调用要读的字段，和导出器上次写出的不同才写（像 `x` 对镜像）；在 `call` 行之后、它的 `c` 行之前，和 `s` 行一样是调用开始时取的。
- `wwrite <族> <CK_ID>`：写，由写钩子打的标记触发，带和帧记录行一样的 `in=` 归属。
- 族名就是上面表里的 `ent`、`mesh`、`grp`、`arr`、`key`、`ttime`（对象行有自己的行种）。族名后面那一段对前四族是 `CK_ID`；`key` 写键码，而且只有 `wread`（只喂，没有映像也没有写）；`ttime` 没有这一段（管理器不是 CK 对象，每个 VM 一份）。其余字段由 W8 定。

**写进规格、留到 N6 的约定**（这一轮重放是唯一的宿主，渲染引擎只当参照）：
- 状态库记录是局部、世界、逆矩阵、标志、父、子次序的唯一主人；没有副本，没有同步点。两份副本加同步点是否决的做法：懒缓存（逆矩阵、盒）会有两份并且分开，而第 4 类引用必须指向块看到的那一份。
- `RCK3dEntity` 保留对象身份、场景图节点和网格；它的变换虚函数转给 reCK2 同一份变换代码，渲染遍历直接读记录里的 `const VxMatrix&`。
- 状态库在三个地方通知宿主：本帧第一次动（`AddMovedEntity`）、盒失效（场景图 `InvalidateBox`）、显示变了。
- `HASMOVED` / `RESERVED2` 照渲染管理器的逐项规则走（`CKRenderManager.cpp`、`RCKRenderManager.h`），“动过的实体”表是有序的、可以重复：
  1. 加入：实体第一次动（传播函数第 2 步置 `HASMOVED` 时）`AddMovedEntity` 把它推到表尾，不查重（`RCKRenderManager::AddMovedEntity`）。
  2. 后处理：表里每一项置 `RESERVED2`（`RCKRenderManager::PostProcess`）。
  3. 前处理（`RCKRenderManager::PreProcess` 调 `CleanMovedEntities`）：按表的次序走，`RESERVED2` 置着的项清 `HASMOVED` 和 `RESERVED2`、移出表；清着的项清 `RESERVED2`、留下，留下的保持原来的次序压紧。
  所以同一个实体在表里有两份时（`Load` 经 `SetMoveableFlags` 清了 `HASMOVED` 却不移出表，之后再动一次），第一份清掉两位并移出，第二份看到 `RESERVED2` 已清，留在表里。所以每个实体在表里出现几次要记着，只靠实体标志复现不了。无渲染的服务器（无渲染的引擎也有渲染管理器）照跑这个循环。
- 物理在它的那一点经把手读 `GetWorldMatrix`、写 `SetWorldMatrix`。
- 验那次改动的方法：从改成读状态库的实验树重新导出同一场景，每一行和改之前的导出逐字节相同。

**物理接口**（写进规格，N6 才接；Physicalize 这一轮一直由记录回答）：带 `CK_ID`、名字、类、当前网格编号的实体把手；`GetWorldMatrix` / `GetLocalMatrix` 返回指向钉住记录的 `const VxMatrix&`；`SetWorldMatrix` 走和块一样的 `WorldMatrixChanged` 路径；物理管理器由宿主登记、经 `GetManagerByGuid` 找到；网格几何只读，仍是 Ballanced 的类。网格读取的清单不完整（建凸包的函数没有读），等有用它的步骤再补。

**留在外面的**：只属于渲染的状态（场景图节点、网格的其余部分、材质、蒙皮、动画、渲染回调、字体、渲染管理器的“动过的实体”表；2D Text 一直由记录回答）；碰撞管理器自己的状态（障碍属性、全配对的 `DetectCollision`）；计算的消息投递、编号回收、属性、随机数状态、Op 读世界的运算（计划“不在这一轮”）。

## 9. 没定的

- ~~标志字里“锁定”“启动过一次”两位算程序还是状态~~：已定（S2），锁定是程序位，启动过一次是状态位，依据见 §2 的标志字拆分。
- ~~执行函数和回调被换掉时程序里怎么表示~~：已定（S3），见 §2 函数块的四项。宿主编号的登记和解析也已定（S7），见 §8.4。
- 行为的编辑器数据（`m_InterfaceChunk`）不进程序。
- ~~名字为 NULL 和名字为空串~~：已定（S4），条目的名字可以是 NULL，见 §2；编码里 NULL 是字符串下标 `0xFFFFFFFF`（§5）。
- §7 里缺的三类接口的归类（N2 前几个块用到的成员已有行，第四轮 W1）。~~生命周期那几个编辑操作的确切定义~~：已定（S3），见 §6。
- 销毁和复制处理一组条目的顺序是 CK `CK_ID` 哈希表（`XHashID`）的遍历顺序，模块不复现，由世界排好给进来；世界那一侧怎么复现它还没做。
- CK 的延迟销毁（`m_DeferDestroyObjects`）、复制时的创建选项（动态对象）和名字规则没有进编辑层。
- 指针类型和原始缓冲区类型的参数值：状态库（§8.1）只存它们的字节，不解释。它们指向堆上的东西（粒子发射器等），N0 里这类原型占块耗时的 58%。按字节拷贝不能当快照，要按原型定“怎么拍、怎么还原”。
- ~~各处重排用的排序对同优先级的条目怎么排~~：已定（S7b）。直接调用这棵 Ballanced 里的那个排序，VxMath 的 `XSort`（§4）。原版 2002 年的 `CK2.dll` 从系统的 `MSVCRT.dll` 导入 `qsort`；主会话 2026-12-19 在 Windows 11 上核对：32 位程序调用它，和 `XSort` 的前身 `XDeterministicQSort` 对拍 20 万组带重复键的随机数组（长度 2 到 5000），零差异；64 位 2 万组，零差异。旧版 Windows 的 `msvcrt.dll` 没有核对。要别的顺序时用构建选项 `RECK2_SORT`（§4）。
- ~~编辑之后状态怎么跟着变~~（第一轮 S5 没做）：第二轮 H2 做了计划列的五条（新条目的初始状态、删掉在途的延迟链接、`SetOwner` 改写“就是所属对象”的值、`SetType` 重置值、`AddSubBehaviorLink` 清掉 `IN_DELAYED_LIST`），见 §8.1 的“编辑之后的状态”；那里也列着还没有状态规则的编辑（`AddSubBehavior` 等换所属对象的编辑、`UseFunction`、复制）。
- ~~**走法之外、调度能碰到的条目**~~（S7 定了保守的做法，第二轮 H2b 改成照 CK）：H2a 起这些条目从创建起就有状态（§8.1），H2b 起读状态的接口也看得到它。CK 的调度会写到走法之外：`FindNextBehaviorsToExecute` 激活起点 IO 列表 `m_Links` 里每个链接的终点 IO，给它的所属行为设 ACTIVE 和 RESERVED0 并压栈，不看链接在不在图的 `m_SubBehaviorLinks` 里、终点行为在不在 `m_SubBehaviors` 里，图循环随后执行它（整棵子树）；`CheckBehaviorActivity` 设终点 IO 所属行为的 ACTIVE；`CheckIOsActivation` 读并清 `m_SubBehaviorLinks` 里每个链接的起点 IO，激活没有延迟的链接的终点 IO，终点是输入 IO 时给它的所属行为设 ACTIVE，但只把 `m_SubBehaviors` 里 ACTIVE 的子行为压栈（都在 `CKBehavior.cpp`）。`RemoveSubBehaviorLink` 只从图的链接列表和延迟表拿掉，`RemoveSubBehavior(int)` 只从子行为列表拿掉，留下指向它的链接，所以这些条目可以不在任何走法里。现在照 CK 做：这样的链接被触发，这样的行为被激活、压栈、执行（压栈的这一条路径上 CK 有一处没定义：迭代栈可以超出 CK 的缓冲区，见 §8.4 的“迭代栈没有容量”一项）；镜像照旧只列走法走到的条目。**这只有单元测试覆盖**（`interp_test` 的“outside every walk”一例，按上面几个函数写的期望）：S9 的两份轨迹（安静的第 1 关、L6 公测回放的前 3000 tick）里没有这样的条目（没有块调用落在走法之外即 `call -1`，每个 IO 的链接列表里的链接都在某个图的链接列表里，走法之外的引用只有输入参数的来源和输出参数的去向指向别的脚本的局部参数），H2b 前后两份轨迹的重放输出逐字节相同；把跳过放回去，这一例失败，重放仍然零差异。所以这条规则是按源码定的，没有用数据验证。
- ~~**运算函数什么时候绑定**~~（S6 留下，第二轮 H8 定）：和 CK 一样在 `Update` 的地方绑定一次（`Values::bind`），记在状态库里（§8.1、§8.3），求值不再查表；之后改了参数类型或登记表，绑定不变，和 CK 相同。程序的编辑层还没有在 `reconstruct_operation` / `update_operation` 里调它（编辑层不认识类型登记表），由编辑的一方调；对照重放在一个运算的条目第一次出现在结构块里时调。
- **值模块没做的**（S6）：`GetStringValue` / `SetStringValue`（每个类型的字符串函数）、`CreateDefaultFunction` / `DeleteFunction`、`SetType` 重置值、`Custom` 以外的那几种复制函数（结构、集合、曲线、存读）的内容、对象参数的 `GetValueObject`。参数的禁用位只是状态库里的一位，值模块不看它（CK 也不看，`IsInputParameterEnabled` 由积木块自己查）。
- ~~镜像里加的种类 8–10（输入参数、目标参数、参数运算的两个输入的禁用位）超出了第一轮计划写的顺序；S8 的导出器要照 §8.2 列出它们~~：已做（S8），导出器照 §8.2 的走法和编码列出全部 11 种项，只有一处不同：值是宿主指针或原始缓冲区的参数（不透明类型）只写状态位和长度，见 [`oracle-trace.md`](oracle-trace.md) §4.1。
- ~~二进制的具体字段布局~~：已定（S4），见 §5。文本转储只输出，没有语法和解析器；要不要能读回来，等有用的地方再定。
- 每个根脚本、和编号无关的结构哈希（设计文档“编译单元”要的那个）：§5 的哈希是整个模块的，和编号有关，不能直接当它用。
- ~~对象引用类型的参数值（指向实体、数组等）怎么编码~~：已定（第四轮 W1，§8.6）。值照 CK 就是 `CK_ID` 的字节，不另编码；取对象的成员经 `CKContext::GetObject` 把它映射成世界区里那个 `CK_ID` 唯一的把手，“不知道”的 `CK_ID` 由门挡住。
- **世界区（§8.6）留下的**：世界对象的建删和编号回收、计算的消息投递、属性、随机数状态、层级包围盒、角色和蒙皮、数组的查找排序打乱和参数列、TT Extra 的堆表的快照、渲染引擎改成读状态库（N6），以及砍掉的成员（`ck-api-map.tsv` 里去向写 `fatal` 的行）。没有记录时初始世界从哪里来（从关卡文件建世界）也还没定。
- 条目的“路径键”（跨进程、跨引擎认同一个条目用的名字）：前两版草稿里有过设想，没有并进来。
- 复制一个根脚本（模块按摆放位置整份复制）是一个编辑操作，还是在更上一层表达。
- 接口归类是照头文件里的声明和名字做的，没有逐个看实现，个别可能归错；77 个编辑类接口里哪些在运行时真的会被调用，要用 N0 的计数方法再量。
