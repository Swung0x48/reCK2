# 图字节码规格（草稿 0，2026-12-19）

> 状态：草稿。§2–§4 的程序部分已经实现（`include/reck2/program/`，第一轮 S2）；其余没有实现。设计文档 `../design.md` §3 的展开。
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

**行为**
- 程序：
  - 种类（图 / 函数块）、原型 GUID 和版本、兼容的类、优先级、所属对象、父图、目标参数；
  - 有序列表：输入 IO、输出 IO、输入参数、输出参数、局部参数；
  - 图：有序的子行为、有序的链接、有序的参数运算；
  - 函数块：原型导入（GUID 和版本，`BehaviorBlockData::m_Guid` / `m_Version`）。回调掩码、执行函数和回调都由原型绑定给出（`CKBehavior::InitFctPtrFromPrototype`；回调掩码只有这一处写，`CKBehavior.cpp:558`，存盘也不写它），所以和参数运算的函数一样不是程序字段。执行函数和回调被 `SetFunction` / `SetCallbackFunction` 换掉的情况怎么表示，见 §9；
  - 标志里属于程序的位：是脚本、有优先级、用函数、有兼容类、可变输入 / 输出 / 参数、顶层、是积木块、发消息 / 收消息、可指定目标、各种“内部创建”、锁定、自定义对话框。
- 状态：
  - 标志里属于状态的位：活着、在等消息、在栈里、上一帧执行过、下一帧激活 / 停用 / 重置、启动过一次；
  - 图：在途的链接表（有序）、迭代栈和下标；
  - 上一次执行的耗时（只用于性能统计）。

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
  - 运算函数不是程序字段：`CKParameterOperation::Update` 每次按运算 GUID 和三个参数的类型向参数管理器查（找不到再把两个输入对调查一次，并记下对调），CK 没有直接设它的接口。所以它由程序推出来（第一轮 S6）。
- 状态：没有自己的；结果在它的输出参数里。

**原型导入**
- GUID + 版本 → 核函数、效果签名（设计文档附录 B）。同一个 GUID 的不同版本是不同的导入。

**一个标志字里混着程序位和状态位。** `CKBehavior` 的标志字既有“用函数”这种结构位，又有“活着”这种状态位，CK 用 `GetFlags` / `SetFlags` / `ModifyFlags` 整个读写。这里把两部分分开存，这三个接口按位拆到两边；改到程序位才算一次编辑。

### 标志字的拆分

两个字各有一个状态位掩码，程序位掩码是它的补，所以两者不相交、合起来是全部 32 位，整字读写拆开再合上不丢东西。**判据：脚本执行时 CK 会写的位是状态位，其余的位（包括 `CKEnums.h` 里没有名字的位，比如行为标志的 `0x800`–`0x2000`）都是程序位**，它们只在编辑、加载、复制、绑定原型时变。**例外只有一个**：链接的 `ACTIVATEDLASTFRAME` 没有人写，按 `CKEnums.h` 的说明算状态位（见下面对象标志的表）。具名常量在 `include/reck2/program/flags.hpp`。

**行为标志（`CKBehavior::m_Flags`）**，状态位掩码 `0x90F00041`：

| 位 | 名字 | 谁写（Ballanced CK2） |
|---|---|---|
| `0x00000001` | 活着 `ACTIVE` | `Activate`、`CheckIOsActivation`、`CheckBehaviorActivity`、`FindNextBehaviorsToExecute`、`ExecuteFunction`（`CKBehavior.cpp:2692-2693`）、`Reset` 对子行为（`:2247`） |
| `0x00000040` | 在等消息 `WAITSFORMESSAGE` | `CKMessageManager::RegisterWait` / `UnRegisterWait` / 投递，`Reset` |
| `0x00100000` | 在栈里 `RESERVED0` | `CKBehavior::Execute`、`CheckIOsActivation`、`FindNextBehaviorsToExecute` |
| `0x00200000` | 上一帧执行过 `EXECUTEDLASTFRAME` | `CKBehavior::Execute`、`CKBehaviorManager` |
| `0x00400000` `0x00800000` `0x10000000` | 下一帧停用 / 重置 / 激活 | `CKScene::ActivateScript`（激活请求，`CKScene.cpp:276-304`）、`CKBehaviorManager::Execute`（应用后清掉）、`CKScene::Init`（`CKScene.cpp:612`）、`CKDebugContext.cpp:71-73`、`Reset` |
| `0x80000000` | 启动过一次 `LAUNCHEDONCE` | `Reset` 设上（`CKBehavior.cpp:2269`）；`Load` 清掉（`:1954`），`Save` 不写出（`:1611`）；CK2 和积木块源码里没有人读 |

其余都是程序位。几个要说明的：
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

- 每个条目在模块里有一个 u32 编号和一个代号（删掉再建时代号加一，防止拿旧编号访问新条目）。
- CK 的对象编号（`CK_ID`）不是这里的编号。它的分配和回收顺序是必须照原样保留的语义，由状态库的对象表管；对象表里记着每个 `CK_ID` 对应哪个条目。
- 每个根脚本有一个结构版本号。任何编辑操作让它所在的根脚本的版本号加一。

## 4. 顺序就是语义

这些列表的顺序会改变执行结果，编码和编辑操作都必须保持：

- 子行为的顺序：活跃子块按这个顺序入栈；
- 链接的顺序：帧开始时按这个顺序扫描；
- 去向的顺序：写输出参数时按这个顺序传播；
- 每个 IO 自己的“从它出发的链接”的顺序：同帧传播时按这个顺序走（`FindNextBehaviorsToExecute`）；
- 输入 / 输出 IO 和各类参数的顺序：积木块按位置访问；
- 参数运算在图里的顺序。

**操作之后的顺序不是调用者给的，是 CK 那套算法算出来的。** 看了 Ballanced 的实现：

- 加子行为：追加到末尾，然后把整个子行为列表按优先级重排（`AddSubBehavior`）；改优先级也会让父图重排（`SetPriority`）；加载之后还会排一次。
- 删 IO、删参数、删子行为：按位置删，其余的相对顺序不变。
- 加子行为还有附带改动：清掉“顶层”位、把所属对象改成父图的、可能改父图的兼容类。

所以编辑操作的定义是“做完之后的程序等于 CK 的实现做完之后的样子”，包括重排和附带改动。重排用的排序是不是稳定的会影响同优先级子块的先后，这要作为一致性测试项逐个核对。

## 5. 编码（草案）

二进制是 u32 字流，另有一一对应的文本形式。参照 SPIR-V 的做法：每条记录的第一个字是“种类（低 16 位）+ 这条记录的字数（高 16 位）”，后面是字段，条目之间按编号引用。

```
头      魔数、格式版本、各类条目的数量
字符串表  名字（UTF-8，按 4 字节对齐）
类型表    用到的参数类型（GUID）
原型导入  GUID、版本
条目记录  行为、IO、链接、输入参数、输出参数、局部参数、参数运算
初值      输出参数和局部参数的初始字节
```

文本形式（示意，语法没有定）：

```
behavior %12 graph "Timer" owner=@All_Gameplay priority=0 {
  in   %13 "In"
  out  %14 "Out"
  local %15 f32 "verifyTime" = 0x00000000
  block %20 proto=@Op v1 { pin %21 f32 <- %15 ; pin %22 f32 <- %30 ; pout %23 f32 -> %15 }
  block %24 proto=@Test v1 { pin %25 f32 <- %23 ; out %26 "True" ; out %27 "False" }
  link %28 %13 -> %20.in0  delay=0
  link %29 %27 -> %20.in0  delay=1
}
```

要求：二进制、文本、内存里的结构三者互转不丢东西；同一份程序算出同一个哈希（派生代码的缓存键要用）。

## 6. 编辑操作

每个操作只改程序，不改状态（新建的条目按 CK 的规则得到初始状态）。

```
行为    block.add / block.remove          子行为进出一张图（带位置）
        block.init                        按原型建好 IO 和参数
        block.set_kind                    图 / 函数块
        block.set_kernel                  执行函数、回调
        block.set_meta                    类型、版本、原型 GUID、兼容类、可指定目标
        block.set_target                  目标参数
        block.set_priority                优先级
IO      io.add / io.remove / io.replace / io.set_type
链接    link.add / link.remove / link.set_ends / link.set_delay
参数    param.add / param.remove / param.replace / param.export
        param.set_type / param.set_meta
        param.set_source / param.share_source
        param.add_dest / param.remove_dest
运算    op.add / op.remove / op.rebuild
通用    set_owner                         换所属对象或所属行为
生命周期（还没有逐个接口对上，见 §9）
        create / destroy                  新建、销毁一个条目；新建会分配对象编号
        script.attach / script.detach     把一个行为挂成某个对象的根脚本 / 摘下来
        copy                              复制（模块按摆放位置整份复制时用）
```

- **一批操作可以一起提交**，所在的根脚本的版本号只加一次。BML+ 的“编辑 + 提交”接口对应一批；单个 CK 接口调用就是只有一个操作的一批。
- **程序允许处在没搭完的状态**。CK 的图是一步一步搭出来的（先建行为，再加 IO，再连线），中间状态必须能表示。所以结构校验不在每次编辑时做，在编译前做；0 档对任何 CK 自己能执行的图都照样执行。
- **编辑和状态的关系**照 CK：比如删掉一条在途的延迟链接，它在状态里的记录怎么处理，按 Ballanced 现在的行为定，逐个操作写进一致性测试。

## 7. 和 CK 接口的对应

脚本这一侧 8 个类自己声明的公开方法共 227 个，逐个归类（[`ck-api-map.tsv`](ck-api-map.tsv)，由 `experiments/scripts/api_methods.py` 抽取、`api_map.py` 归类）：

```
改程序（编辑操作）                 77
读程序（把手、数量、常量）           64
写状态                           27
读状态                           27
交出指向状态库的裸指针               9
执行代码（块函数、回调、求值）        7
程序位和状态位混在一起（标志字）       3
其它（编辑器数据、类型转换、报错）     13
```

几处要注意的：

- **读参数的值可能触发求值。** 来源是参数运算的输出时，`GetValue`、`GetReadDataPtr` 会先算一遍运算并写它的去向。所以这几个“读”接口在这种来源上等于一次执行，次数和顺序都是语义。
- **写值有两种。** `SetValue`、`CopyValue` 会按顺序传播给去向；`GetWriteDataPtr` 拿指针直接写，不传播。两种都要保留。
- **优先级算程序。** `SetPriority` 会改变调度顺序，优化时对栈顺序做的证明依赖它，所以算一次编辑。
- **`Replace*` 和 `Export*`** 是把已有的 IO 或参数对象换进、挂到别处，对应 `io.replace`、`param.replace`、`param.export`。它们在运行时是否真的被调用，N0 的计数里没有单独看。
- **裸指针 9 个**：参数的读指针和写指针，以及 `CKBehavior` 上按位置取的几个。规则见设计文档 §5。
- **这张表不是全部接口面。** 还缺三类，都还没有归类：
  - 从 `CKObject` 继承来的：名字的读写、对象编号、`GetObjectFlags` / `ModifyObjectFlags`。**对象标志字是第二个“程序位和状态位混在一起”的字**：IO 的活跃位、输入参数的禁用位和共享位、输出参数的“是运算输出”“是设置”都存在里面。
  - 生命周期：context 上的创建、销毁、复制，`CKBeObject` 上的 `AddScript` / `RemoveScript` / `RemoveAllScripts`，以及各类自己的 `Load` / `Save` / `Copy` / `PreDelete`。创建会分配对象编号，而编号的分配顺序是必须照原样保留的语义。
  - 管理器上和脚本有关的接口（行为管理器、参数管理器的类型和运算注册）。

## 8. 0 档需要的状态

就是 §2 里所有“状态”字段的总和，按根脚本连续放在状态库里。它和 Ballanced 现在散在各个对象里的内容一一对应，所以 0 档可以逐次调用和没改的 Ballanced 比（设计文档 §10）。

## 9. 没定的

- ~~标志字里“锁定”“启动过一次”两位算程序还是状态~~：已定（S2），锁定是程序位，启动过一次是状态位，依据见 §2 的标志字拆分。
- 执行函数和回调被 `SetFunction` / `SetCallbackFunction` 换成不是原型给的那个时（BallanceMMO 运行时换过随机数块的函数），程序里怎么表示：和核函数接口一起定（第一轮 S3 的 `block.set_kernel`、S7）。回调参数 `m_CallbackArg` 是宿主指针，不进程序。
- 行为的编辑器数据（`m_InterfaceChunk`）不进程序。
- 名字为 NULL 和名字为空串：CK 分得开（`CKObject::SetName` 存 `CKStrdup(Name)`，`CKStrdup` 只对 NULL 返回 NULL，`CKGlobals.cpp:763-771`），链接和参数运算的参数建出来名字是 NULL（`CKParameterOperation.cpp:60-75`）。S2 的条目名字是 `std::string`，分不开。S4 的编码定字符串表时一起定。
- §7 里缺的三类接口的归类，以及生命周期那几个编辑操作的确切定义。
- 指针类型和原始缓冲区类型的参数值在状态库里是什么。它们指向堆上的东西（粒子发射器等），N0 里这类原型占块耗时的 58%。按字节拷贝不能当快照，要按原型定“怎么拍、怎么还原”。
- 各处重排用的排序对同优先级的条目怎么排。这棵 Ballanced 里是 BallanceMMO 换上的确定性快排（各平台结果相同）；原版用的是 2002 年 C 运行库的 `qsort`，两者是否一致没有核对。
- 文本语法；二进制的具体字段布局。
- 对象引用类型的参数值（指向实体、数组等）怎么编码：这要等世界对象进状态库那一步的设计。
- 条目的“路径键”（跨进程、跨引擎认同一个条目用的名字）：前两版草稿里有过设想，没有并进来。
- 复制一个根脚本（模块按摆放位置整份复制）是一个编辑操作，还是在更上一层表达。
- 接口归类是照头文件里的声明和名字做的，没有逐个看实现，个别可能归错；77 个编辑类接口里哪些在运行时真的会被调用，要用 N0 的计数方法再量。
