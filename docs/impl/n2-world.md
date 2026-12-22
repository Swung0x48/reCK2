# 第四轮计划：世界状态进状态库（N2）

> **暂停（2026-12-22）。** 用户定了范围：“注意我们这边只是想要重造一个脚本的编译和执行引擎，理论上其他的内容都不在我们的scope内”。实体、组、数组、包围盒、碰撞这些世界状态，doyaGu 的 CK2 和渲染引擎里已经有，不属于脚本引擎。W1、W3 到 W7 已在主线，先留着；W8（导出）做了一半，没有提交；其余不开始。已有的这部分去留，等“reCK2 怎么接进他的 CK2”定了再说。

只是计划：这份文档没有建构、没有运行、没有改 reCK2 和它的工作树里的任何东西。草稿一把三份方案（“块优先”“状态模型优先”“验证优先”）合成一份，五份读源码的报告（积木块、CK2、reCK2、轨迹、设计）是共同的材料；草稿二按两份审核（“语义”“可行性”）改过，每条审核意见的去向列在文末“审核意见的去向”。仓库里的事实按 `75b4bec`（main）核对；导出器链和 x87 分支的提交号见“已经核对的事实”。轨迹里数出来的数目都不在正文里，只在本机报告里。

## 这一轮做成什么样

- **目的。** 玩法排行（一个模型，不是测量；只用它的次序）最靠前的块是 TT Scaleable Proximity、TT Extra、TT Set Dynamic Position、Get Nearest In Group、Box Box Intersection、Physicalize、Test、Key Event、Op、Get Cell。前五个都读实体的几何（位置、矩阵、包围盒、组）并做浮点运算。今天 reCK2 只真跑这些块里的 Test 和 Op；其余由记录回答。这一轮让它们在重放里用 reCK2 状态库里的世界状态真跑，这是跨块优化和特化的前提。
- **这一轮结束时：**
  - 状态库里有一块“世界区”，按 CK_ID 存：对象行（类、名字、对象标志、脚本数组；“有”“确知没有”“不知道”三种状态）、实体变换（局部、世界、逆矩阵和它的有效位、可动标志、父、有序的子、当前网格、有没有蒙皮）、实体包围盒、网格边界（只喂）、组、数组、TT 工具箱时间管理器的两个字段。`Store::restore` 和 `==` 覆盖它。
  - 把手层给这些状态配上 CK 的类：一个实体类（`CK3dEntity` 是纯接口，reCK2 自己给实现）、`CKGroup`、`CKDataArray`、一个只有 `IsKeyDown` 的输入管理器、一个只有盒盒相交的碰撞管理器、原样编进来的 TT 时间管理器，以及 `GetObject`、`GetTarget`、参数取对象这一组成员。把手的 C++ 类由对象行定，一个 CK_ID 一生只有一个把手。
  - 前几个块读的插件参数类型（TT 工具箱的 Proximity、Check Axis? 等）照源码登记，重放的“类型没登记”门不再先挡下它们。
  - 轨迹导出器给出世界记录；重放先“喂”（调用前从记录装入世界状态，调用后比较写入），再“拥有”（状态库自己带着世界状态走，调用前的记录只用来比较）。
  - 在重放里真跑：Proximity（倒数、关掉、测距三条路径；重心路径由门挡住）、Set Dynamic Position（参考系为空）、Get Nearest In Group、Box Box Intersection（层级标志为 0）、Get Cell、Set Cell（无参数列）、TT_Timer、TT Get Time、TT Extra（回调白名单内）；Key Event 要用户定第 8 条。第三轮计划（n3-compile.md）“这一轮之后”表里“Gameplay_Energy 跑在真的块体上”在等的正是数组单元格和 TT 时间管理器；这一轮之后，Gameplay_Energy 的稳态帧和计分帧里有多少次执行除 2D Text 以外全是真调用，由 W12 在本机报告里数（推断：会多于零；那个根用到的块没有逐个列过，Op 读世界的运算仍由记录回答）。
- **完成线**（设计 §11 的 N2：“同上，加 API 一致性测试”）分三层，每层只声称它能声称的：
  1. 图状态：和 N1 一样，每次执行之后逐项相同。
  2. 世界状态，在轨迹走到的路径上：每个真调用读到的世界值和导出时没改的 Ballanced 一样，写出的世界值逐位相同；“拥有”的族里，调用前的记录和状态库没有说不清来源的差。这是设计 §10 的“API 一致性”（同一场景里每个读接口返回 Ballanced 返回的），但只到轨迹走到的路径。
  3. 轨迹走不到的路径（层级规则、奇异矩阵、`DONTUPDATEFROMPARENT`、字符串单元格……）：少量表驱动的手写测试照钉住的源码检查规则，故障注入证明检查会响。这一层不说“和 Ballanced 一样”，只说“和源码写的规则一样”。和 Ballanced 一样的证明要么等新的导出，要么等“金标准工具”（要用户定的第 4 条）。
- **不在这一轮：** 计算的消息投递、CK_ID 按 CK 顺序回收、激活账本世界那一半里 TT Extra 用不到的部分、属性、随机数状态、层级包围盒、Op 读世界的运算、物理、渲染回调、声音、渲染引擎改成读状态库（要用户定的第 2、7 条）；`HASMOVED` / `RESERVED2` 这两个可动标志位的建模（理由见 W4）；`GetPosition` 的第三个分支、`InverseTransform`、`SetWorldMatrix`、`SetLocalMatrix`、`GetBaryCenter`（门允许的路径上没有调用者，见“范围”）。

## 几个定义

- **世界记录**：导出器写的新行种，带世界状态（名字在 W1 的规格里定）。分四种：**对象行**（类、名字、脚本数组，或“确知没有”；在第一次用到这个 CK_ID 的行之前写）、**映像**（一个对象第一次被跟踪时它这一族的整行，以及载入、删除检查之后的整行）、**调用前读**（调用要读的字段，和导出器上次写的不同才写，像 `x` 对镜像）、**写**（由写钩子打的脏标记触发，带和帧记录行一样的 `in=` 归属）。
- **CK_ID 的三种状态**：**有**（有对象行）、**确知没有**（导出器写了它不存在或已删除）、**不知道**（没有记录）。CK 的 `GetObject` 只对不存在的对象返回空；reCK2 只对“确知没有”返回空。真调用里对“不知道”的 CK_ID 调 `GetObject` 是致命的（后备：门本该先挡下）。
- **跟踪集**：每个原型一张“可达表”列出它的调用能读到的对象，包括**取决于数据的**：实体参数、目标、所有者、组的全部成员、数组目标和它的对象列单元格里的 CK_ID、TT Extra 目标的整棵子树（名字和脚本数组）和击中框组的成员。对每个原型会写的实体，再加上它的直接父和整棵子树（`*Changed` 只读直接父的世界矩阵和逆矩阵，`CK3dEntity.cpp` 2117-2120、2186-2188、2244-2247 一带，审核核对）。只有跟踪集里的对象有世界记录和状态库记录。
- **外面的写**：不在任何真调用里的世界写：物理每步写回（经 `SetWorldMatrix`，physics_RT `CKIpionManager.cpp:1543`，已核对）、宿主、仍由记录回答的块。在“喂”和“拥有”两种阶段里都从写记录装进状态库。
- **喂 / 拥有**：每一族在重放里的两种检查方式（一个开关）。喂：调用前读装入状态库，块真跑，它的写和写记录比较。拥有：调用前读只比较，差了而又没有外面的写可以解释，就是 reCK2 的错。网格边界这一轮只喂。
- **世界算术接缝**：reCK2 状态库自己做的矩阵、包围盒、相交运算放在一个单元（暂名 `world_math.cpp`），只按名字调用钉住的 VxMath 函数和内联，用导出构建的编译选项编（不许 FMA、同样的浮点开关）。它**不**覆盖块和插件单元里的 VxMath 内联（`Vx3DMatrixFromRotation`、`Magnitude`、`VxOBB` 的构造……都是头文件内联，编进块自己的单元），也不覆盖 C 运行库的 `powf`、`cosf`、`sinf`。所以以后的 x87 变体要替换**所有外来单元**的 VxMath 头文件和源文件，以及这些运行库函数；接缝只是让状态库这边没有第二处要换。

## 范围

### 哪些族进来、什么次序、为什么

| 次序 | 族 | 让哪些块能真跑 | 浮点 |
|---|---|---|---|
| 0 | 插件参数类型（不要世界） | 解开“类型没登记”门：Proximity、Key Event 等 | 无 |
| 0 | （不要世界）Proximity 的倒数路径 | Proximity 的倒数调用和关掉的调用 | 无 |
| 1 | 对象行 + 参数取对象 + 目标 | 所有世界块：都先把参数里的 CK_ID 变成对象 | 无 |
| 2 | 实体变换 | Proximity 测距、Set Dynamic Position、Nearest 的一半 | 经接缝 |
| 3 | 组、数组 | Nearest、Get Cell、Set Cell、TT Extra 的击中框 | 无 |
| 4 | 按键字节、TT 时间管理器 | Key Event、TT_Timer、TT Get Time | 只有块自己的加法 |
| 5 | 包围盒（网格边界作输入）+ 盒盒相交 | Box Box Intersection | 经接缝 |
| 6 | 块发起的场景激活和它的回调、行为管理器状态 | TT Extra | 块自己的 |

实体排在组和数组前面，因为排行前五个块里有四个要它，它是关键路径；组、数组、按键、时间在 reCK2 这边的代码互不依赖，和实体并行写（见依赖图）。导出器那边实体的记录最难（要给渲染引擎加补丁目标），也排在 CK2 那几族前面，理由相同；导出器先用最小的一步（目标链、对象行、开关、不扰动检查）证明自己。

**为了不过度设计而砍掉的：** `GetPosition` 的第三个分支（参考系不是父）只由带参考系的 Set Dynamic Position 走到，门把它挡在外面；TT Extra 的 `GetPosition(&pos, target)` 是对目标的直接子调用的（`GetChildOfTarget` 只看直接子），走父分支。`SetWorldMatrix`、`SetLocalMatrix` 没有一个列出的块调用；物理写回以写记录进来。重心路径和 `GetBaryCenter` 轨迹里从没走过、只能故障注入，留给以后。这些成员这一轮致命，门挡住能挡的路径。

### 留在外面的，和 reCK2 给它们的接口

- **物理（physics_RT / IVP）。** 写进规格、N6 才接：带 CK_ID、名字、类、当前网格编号的实体把手；`GetWorldMatrix` / `GetLocalMatrix` 返回指向钉住记录的 `const VxMatrix&`；`SetWorldMatrix` 走和块一样的 `WorldMatrixChanged` 路径；物理管理器由宿主登记、经 `GetManagerByGuid` 找到；网格几何只读，仍是 Ballanced 的类。物理每步的写回在重放里是外面的写；物理正是经 `SetWorldMatrix` 写回的，所以 `WorldMatrixChanged` 的钩子覆盖它。Physicalize 这一轮一直由记录回答。网格读取的完整清单没有读完（建造凸包的函数没读），所以接口里网格那一项不完整，等有用它的步骤再补。
- **只属于渲染的状态** 留在渲染引擎：场景图节点、网格（除了这一轮只喂的边界）、材质、蒙皮、动画、渲染范围、渲染回调、字体、渲染管理器的“动过的实体”表。2D Text 一直由记录回答。
- **碰撞管理器自己的状态**（障碍属性、边界管理器、全配对的 `DetectCollision`，后者的配对次序取决于堆地址）不进来。Box Box 只把管理器当两个实体状态的纯函数用；reCK2 只实现 `BoxBoxIntersection`，其余成员致命。

## 每一族怎么放

### 共同规则

- **住在哪：** 一块世界区，是 `state::Store` 的成员，按 CK_ID 索引；记录放在只在末尾增长的容器里（和参数值同一条地址规则，`store.hpp` 头注释），交出去的地址在记录的一生里不动。放进 `Store` 是为了让 `restore`、`==` 覆盖它，并且不碰 `vm.hpp`。`Store` 的 `==` 今天是 `= default`（`store.hpp:188`），所以世界区自己定义 `==` 和拷贝（字符串按内容比、深拷贝，见数组）。世界对象不成为程序的 `Kind`（那要动编解码、镜像、`lean`）。
- **把手：** 每个世界 CK_ID 一个 C++ 把手对象，放在 `Context` 里，分配一次、一生不动（TT Extra 跨帧拿着实体的裸指针；`GetPosition` 用指针比较 `Ref == m_Parent`，渲染引擎 `CK3dEntity.cpp:1486-1492`，所以同一个 CK_ID 绝不能有两个把手）。**把手的类由对象行定**：今天 `Context::world_object`（`context.cpp:531-538`）在第一次被问到时给任何所有者建一个普通的 `CKBeObject` 把手（H9 的 `WorldObjectHandle`），可能早在知道类之前（`GetOwner`，或投递消息的 `set_last_frame_messages`）；`GetTarget` 在没有目标参数时返回所有者（钉住的 CK2 `CKBehavior.cpp:136-139`）。规则：
  - 带世界记录的轨迹里，导出器在第一次用到一个 CK_ID 的行之前给它写对象行（见导出器第 2 项）；把手照行里的类建；对“不知道”的 CK_ID 要把手是致命的，没有 `CKBeObject` 退路。
  - 没有世界记录的轨迹（今天所有的）照 H9 不变：所有者是普通的 `CKBeObject` 把手；需求位里带世界族的块一律由门挡住，不真跑。
  - 一个已经有把手的 CK_ID 后来来了类不同的对象行：重放报问题，这个 CK_ID 不再交给真块。
  - H9 的上一帧消息和等消息计数搬进按类建的把手。
- **内联成员和字段规则：** 有几个块用的成员是头文件内联、读把手自己的字段：`GetID`（`m_ID`）、`GetName`（`m_Name`）、`IsVisible`（`m_ObjectFlags`），钉住的 `CKObject.h` :94、:132、:144-146。世界把手照已有的字段规则（`handles.hpp` 头注释、`Context::sync` / `check_fields`）保留 `m_ID`、指向对象行字符串的 `m_Name`、`m_ObjectFlags` 的显示位；`inline_check.cmake` 加 `IsVisible`、`IsHierarchicallyHide`。其余成员读写记录；没实现的成员中止，并在 `docs/spec/ck-api-map.tsv` 里有一行。
- **API 类别（设计 §5 没列实体、组、查找）：** 世界值的读算第 3 类（状态读）；值的写算第 2 类（状态写）；**会填懒缓存的读**（`GetBoundingBox`、`GetInverseWorldMatrix`）也算第 2 类；交出指针或引用的算第 4 类（钉住）。
- **浮点：** 状态库这边的矩阵、包围盒、相交运算全部经世界算术接缝；手抄的浮点式子只有一处：渲染引擎里内联写的逆矩阵平移的增量补丁（`CK3dEntity.cpp` 2251-2268 一带），挨着它的出处。无网格时的点包围盒只是拷贝（`UpdateBox` 的无网格分支：世界盒的最小最大都取世界平移，局部盒清零），不是算术。块自己的浮点代码（Proximity 的 `powf` 和 `double` 转 `int`、Set Dynamic Position 的阻尼、Nearest 的 `sqrtf`、TT Extra 的旋转）原样和块一起编，不经接缝。用 C 运行库超越函数的块，逐位只对导出构建的那个 C 运行库成立；别的平台的 CI 结果不算证据。
- **快照：** 每一族扩展 `Store::restore`（原地写、大小不变就不换地址），配一个往返测试。快照的速度、写时复制、BallanceMMO 的切换都不在这一轮（设计附录 F 把切换放在 N6）。
- **编辑：** 前几个块在轨迹走到的路径上不做结构编辑（不加行、不加成员、不换父）。结构编辑的成员在这一轮中止，或由门挡住；结构编辑作为外面的写，以映像记录的形式进来。不加“结构版本”计数器：这一轮没有读它的人。

### 对象行（W3）

- **布局：** 每个世界 CK_ID：三种状态之一；“有”的带类号、名字（自己的字符串）、对象标志、脚本数组（有序的脚本 CK_ID；`GetScript`、`GetScriptCount` 读对象自己的 `m_ScriptArray`，钉住的 CK2 `CKBeObject.cpp:257-265`，不是行为管理器的表）。脚本条目仍在 `vm::ObjectTable`。
- **把手：** `CKContext::GetObject` 先查脚本条目再查世界区：“有”给把手，“确知没有”返回空，“不知道”致命；`CKIsChildClassOf` 用已有的类层级；`GetClassID`、`GetName`、`GetID`；`CKBehavior::GetTarget`（有目标参数时用 `CKParameterManager::TypeToClassID`，今天是桩，`fatal_stubs.cpp:183`）、`GetInputParameterObject`、`Get/SetOutputParameterObject`、`Get/SetLocalParameterObject`、`CKParameter::GetValueObject`（对象参数已经存 CK_ID，只要把 CK_ID 映射到把手）。
- **钉住：** `GetName` 指向行里的字符串，行在它就在。
- **逐位：** 这一轮里行连同编号都来自轨迹；reCK2 不建不删世界对象（CK_ID 回收在范围外）。

### 实体变换（W4）

- **布局：** 每个实体一条记录，CK 布局、矩阵 16 字节对齐：局部、世界、逆世界三个 `VxMatrix`；可动标志字；对象标志的显示部分；父 CK_ID 和有序的子 CK_ID；当前网格 CK_ID；有没有蒙皮（只读）。
- **读：** `GetPosition(p, ref)` 的两个分支（无参考系：世界矩阵第 3 行；参考系是父：局部矩阵第 3 行；别的参考系致命）；`GetWorldMatrix`、`GetLocalMatrix`、`GetInverseWorldMatrix`（懒填、置有效位）；`Transform`（Nearest 的参考系，轨迹里它总有参考系）；`GetParent`、`GetChildrenCount`、`GetChild(i)`。`GetMoveableFlags` 致命：列出的块没有一个调它（见下面 `HASMOVED` 那一条的 grep）。
- **写：** `SetPosition(p, ref)`（无参考系时直接拷进世界矩阵第 3 行；有参考系时不分是不是父，一律 `ref->Transform` 直接写进世界矩阵第 3 行，然后 `WorldPositionChanged`；渲染引擎 `CK3dEntity.cpp:1455` 起，已读。TT Extra 用相对目标的那一种）、三个传播函数 `WorldMatrixChanged`、`LocalMatrixChanged`、`WorldPositionChanged`：子按次序、`KeepChildren`、跳过 `DONTUPDATEFROMPARENT` 的子；`WorldPositionChanged` 在逆矩阵有效时**只补平移**；`Show` / `Show(CKHIDE)`（写对象标志和可动标志的显示位，照 `ModifyMoveableFlags` 的同步规则，`CK3dEntity.cpp:1146-1170`）。
- **逆矩阵是状态，不是缓存。** 增量补丁和完整求逆是不同的算术；而且矩阵奇异（`|det| < EPSILON`）时完整求逆给单位阵（钉住的 VxMatrix.inl 标量分支 :349，SIMD 分支 `VxSIMDInverseAffineMatrix` 同一规则），补丁却写进取负的平移。所以动的那一刻有效位是什么会改变以后的位。逆矩阵和有效位都在记录里、都比较。
- **`HASMOVED` / `RESERVED2` 这一轮不建模、不比较。** 理由：列出的块没有一个读可动标志（按名字在九个块的源码里 grep 过，Proximity 里的两处命中是 `GetBaryCenter`）；这两位由渲染管理器的“动过的实体”表决定，而那张表可以含同一个实体两次（`AddMovedEntity` 是不查重的 `PushBack`，`RCKRenderManager.h:78`；`Load` 经 `SetMoveableFlags` 清 `HASMOVED` 但不把实体移出表，之后的移动再推一次；`CleanMovedEntities`、`PostProcess` 逐项处理，`CKRenderManager.cpp` 340-351、822-838），只靠实体标志和两个帧函数复现不了。传播函数照源码置 `HASMOVED`（同一段代码），比较时把这两位屏蔽掉，写明理由。每个实体在表里出现几次、前处理后处理逐项怎样做，写进 N6 的约定。
- **钉住：** 三个矩阵的 `const&` 地址在记录一生里不动，值到下一次动之前有效（设计 §5 第 4 类）。

### 组（W5）

- **布局：** 每个组：有序的成员 CK_ID、共同类号和它的脏位。块只经导出的非内联函数碰这些字段（读者 ck2 在积木块源码里 grep 过），所以内部存 CK_ID 可以。
- **把手：** `GetObjectCount`、`GetObject(i)`、`GetCommonClassID`。`IsInGroup` 这一轮没有块要，中止。
- **逐位：** 成员次序；Nearest 用严格的 `<`，相等时留第一个；成员没有记录时 Nearest 的 `CKIsChildClassOf` 会把它悄悄跳过，所以门要求每个成员都是“有”或“确知没有”。

### 数组（W5）

- **布局，照 CK：** 格式数组（每列名字、`CK_ARRAYTYPE`、参数 GUID）；有序的行，每行一段 `CKUINTPTR` 字（x86 上 4 字节、x64 上 8 字节）；键列和排序缓存（`m_Order`、`m_ColumnIndex`）。**每个单元格存、记录完整的 `CKUINTPTR` 字**：x64 上整数单元格的高半字有两种写法，`SetElementValue` 和 `SetElementValueFromParameter` 经 `CKDWORD` 零扩展（钉住的 CK2 `CKDataArray.cpp` 575-583、626-632），`SetElementStringValue` 的整数路径是 `static_cast<CKUINTPTR>(int)` 符号扩展（:710，`intValue` 来自 `atoi`）；`GetElement` 交出整个字。对象单元格存 CK_ID。字符串单元格：字符串由世界区拥有（`std::string`），单元格的字指向它的数据（空串字为 0；Get Cell 按 `(char*)*e` 读，`ArrayGetElement.cpp:119-127`），`restore` 重新指过去，`==` 按内容比。**参数列由门拒绝**：它的单元格是带自己 CK_ID 的 `CKParameterOut*`，要 CK_ID 分配。
- **把手：** `GetElement`、`GetColumnType`、`GetColumnCount`、`GetRowCount`、`GetRow`、`SetElementValue`、`SetElementValueFromParameter`、字符串那条路；Get Cell 要的 `CKParameterOut::GetParameterClassID`（今天 `src` 里没有定义）。查找、排序、打乱、列运算中止：它们用进程级静态量和 CRT `rand()`，要先有每个 VM 的家。
- **逐位：** 单元格的字从不转换；写排序列清 `m_Order`（:595-596）。
- **钉住：** `GetElement`、`GetRow` 指进行缓冲；行缓冲在行存在时不动，行的次序在加删行和排序时会动（CK 的规则）。

### 按键和 TT 时间管理器（W6）

- **按键：** Key Event 只用 `IsKeyDown`（钉住的 `KeyEvent.cpp:108`，从不调 `GetKeyboardState`）。reCK2 自己的 `CKInputManager` 子类只实现 `IsKeyDown`，读每次调用前喂进来的按键字节，其余致命。按键只“喂”不“拥有”；没有钉住的按键数组，也没有松开回空闲那一步。
- **TT 时间管理器：** 钉住的 `TT_Toolbox_RT/TimeManager.h` 和 `TimeManager.cpp` 原样编，每个 VM 一个。它的读写成员是内联的（`.h` :33-50）；构造在 `.cpp` 里，调 `CKContext::RegisterNewManager`（`.cpp` :3-8）。**唯一的主人是状态库**：两个字段 `m_Timing`、`m_Time` 存在世界区；每次真调用 TT_Timer、TT Get Time 之前 `Context` 把它们写进管理器对象，调用之后读回（字段规则的两个方向）；`restore`、`==` 只看状态库那份。把手层定义 `CKBaseManager` 的构造和析构（钉住的 CK2 `CKBaseManager.cpp:5-17`）。
- **管理器登记：** `CKContext::RegisterNewManager` 在 reCK2 里是往每个 VM 的管理器表里插一项（CK 的版本另外重建排序表、按开关调 `OnCKInit`，`CKContext.cpp:748-760`；reCK2 不做，写明）；`GetManagerByGuid` 查同一张表，未登记的 GUID 返回空（和 CK 一样，`CKContext.cpp:657-662`）。表里：输入管理器、TT 时间管理器、碰撞子集（W7）、以后宿主登记的物理。
- **帧时间：** TT_Timer（`Timer.cpp:95-96`）、Set Dynamic Position（:151）、TT Extra（:610）读 `behcontext.DeltaTime`，它们的行带 `FrameTime` 需求位（已有的位，重放已经检查）。

### 包围盒和盒盒相交（W7）

- **布局：** 实体记录里加局部盒、世界盒。网格一条行：局部盒和 `VXMESH_BOUNDINGUPTODATE` 位，按网格 CK_ID，**只喂**。理由：`UpdateBox` 经 `RCKMesh::GetLocalBox` 读网格的盒，位清着时那是从顶点重算的懒填（`CKMesh.cpp:975-981`、`UpdateBoundingVolumes`；`VertexMove` 清这一位，:619-623），reCK2 没有顶点，重做不了；网格还是共享的，别的实体的调用能填它或让它失效。
- **门：** Box Box 只在两个实体各自满足下面之一时真跑：`USERBOX` 置位；或者有网格、调用前读里网格位置位、而且没有蒙皮；或者没有网格。否则由记录回答（门原因“网格边界没记录”）。`UpdateBox` 对有蒙皮的实体合并骨骼盒（`CalcBonesBBox`），不只是角色，所以“没有蒙皮”是单列的条件。
- **把手：** `GetBoundingBox(local)` 跑 `UpdateBox`（写盒和位，是第 2 类；条件是实体 `UPTODATE` 清着**或**网格位清着，`CK3dEntity.cpp:2995-3026`）并返回钉住的引用。层级盒、角色、蒙皮由门挡住。
- **碰撞子集：** reCK2 的 `CKCollisionManager` 只实现 `BoxBoxIntersection`：读两个世界矩阵和局部盒，调 `VxIntersect::OBBOBB`。先试原样编插件源码；链不上就写一个其余成员致命的类（这样就是手抄，见风险）。`VxIntersect_BoxBox.cpp` 单独链不上：它的 `VxIntersectDispatchRebuild` 调另外四个文件里的四个重建函数（Plane、Sphere、Frustum、FaceFace），那几个又要 `VxVector.cpp`，所以六个文件一起编。**分派表是标量的那一张**（W7 查明）：导出构建把 VxMath 链成静态库，不走 `DllMain`，没有别处重建分派表；出处在 `src/ck/CMakeLists.txt` 的注释和规格 §8.6。

### TT Extra 的那几块（W14 核心、W15 重放）

- `Show` / `Show(CKHIDE)` 在 W4。
- `CKScene::Activate` / `DeActivate`（脚本和对象）进激活账本：场景描述的 ACTIVE 位、下一帧表、`ActivateScript` 带重置时置 `RESETNEXTFRAME`、读所有者的 `IsActiveInCurrentScene`（今天是桩，`fatal_stubs.cpp:185`）；`CKBehavior::Activate` 对另一个脚本；`GetScript`、`GetScriptCount` 读对象行的脚本数组（`GetScript` 今天是桩，:186）；`GetCurrentScene`。行为管理器的成员和下一帧表搬进世界区（它们的次序取决于全部历史，快照要带上）——这是第一个需要它们可恢复的步骤。`ActivateBeObject` 激活时带重置会 `Load` 初始值（`CKScene.cpp:244-247`），TT Extra 不走（它对对象只调 `DeActivate`），这一轮致命。
- **回调是同步的。** `ActivateBeObject`、`ActivateScript` 在返回之前对脚本的每个子行为调 `CallSubBehaviorsCallbackFunction(ACTIVATESCRIPT / DEACTIVATESCRIPT)`（钉住的 CK2 `CKScene.cpp` 224-311）。会响应的块包括 TT Extra 自己（`DEACTIVATESCRIPT` → `ResetExtra`，`Extra.cpp:974-983`）和 GeneralParticleSystem（`ShowParticles`，`GeneralParticleSystem.cpp:459-462`）。reCK2 今天对没编进来的原型静默返回 `CK_OK`（`context.cpp` 458-462、491-494），`src` 里没有 `CallSubBehaviorsCallbackFunction`。所以：
  - W14 实现 `CallSubBehaviorsCallbackFunction`（照 CK 的次序，经已有的 `call_callback`）。
  - W15 的门：TT Extra 只在“它这次可能激活或停用的每个脚本里，回调掩码带 `ACTIVATESCRIPT` / `DEACTIVATESCRIPT` 的每个子行为，都是 TT Extra 那一行的回调白名单上的原型，**并且**这些子行为里每个有自己状态的实例（比如另一个 TT Extra 实例：`ResetExtra` 会解引用它的堆表指针）按和调用者同一条规则仍保有自己的状态（同一次重放里它自己的 `Initialize` 真跑过、之后没有记录改写它的局部）”时真跑（起初白名单只有 TT Extra 自己）；脚本来自对象行的脚本数组，掩码来自程序。否则由记录回答，门原因“回调不能跑”，次数进本机报告。这样真调用里发生的回调都由 reCK2 跑，调用归属的写就该和 reCK2 的写相等，检查 (c) 照常成立。
  - 不加“回调深度”标记：有了这道门，它只帮诊断；W15 若出现说不清的差再加。
- **堆表**（`SmallBall*` 在一个指针类型的局部里）：状态库不收。只有同一次重放里这个实例自己的 `Initialize` 真跑过，它才真跑；任何改写它局部的记录让它回到记录（已有的不透明门，`own_state` 不带 `state_from_load`，因为加载回调把表指针置空）。快照不覆盖它（设计 §13 的 19 个堆状态原型）。

## 渲染引擎和宿主

- **这一轮重放是唯一的宿主。** 状态库拥有跟踪集里的变换；渲染引擎只当参照：经导出器给出记录，并作为传播规则的出处。
- **写进规格、留到 N6 做的约定：**
  - 状态库记录是局部、世界、逆矩阵、标志、父、子次序的**唯一主人**；没有副本，没有同步点。
  - `RCK3dEntity` 保留对象身份、场景图节点和网格；它的变换虚函数转给 reCK2 同一份变换代码，渲染遍历直接读记录里的 `const VxMatrix&`。
  - 状态库在三个地方通知宿主：本帧第一次动（`AddMovedEntity`）、盒失效（场景图 `InvalidateBox`）、显示变了。`HASMOVED` / `RESERVED2` 照渲染管理器的逐项规则走：每个实体在“动过的实体”表里出现几次要记着（`Load` 之后会出现两次），前处理、后处理对每一项照 `CleanMovedEntities`、`PostProcess` 的次序做。无渲染的服务器（无渲染的引擎也有渲染管理器，headless 引擎启动时检查它）照跑这个循环。
  - 物理在它的那一点经把手读 `GetWorldMatrix`、写 `SetWorldMatrix`。
- **否决的做法：两份副本加同步点。** 懒缓存（逆矩阵、盒）会有两份并且分开，而第 4 类引用必须指向块看到的那一份。
- **验 N6 那次改动的方法**（写下来，不在这一轮做）：从改成读状态库的实验树重新导出同一场景，每一行和改之前的导出逐字节相同。

## 怎么对

### 导出器的新内容（W8 到 W10，都只在导出构建里，开关默认关）

1. **目标链（W8）。** `CallLines` 今天只沿 `m_InParameter` 走（`CKDiagOracle.cpp` 576-621），从不跟 `m_InputTargetParam`；目标来自走查之外的对象时，轨迹不说它是谁（Get Cell 的数组、Set Dynamic Position 移动的实体都是这样）。加一圈循环，不要新钩子。
2. **对象行（W8）：** 每个 CK_ID 在第一次被用到的那一行**之前**写对象行（类号、名字、脚本数组），或者“确知没有”。“被用到”包括：`B` 行的所有者、目标、消息的发送者和接收者、`s` 行里对象参数的值、世界记录里的对象；W10 之后还有对象列单元格的值、组的每个成员，W9 之后还有 TT Extra 目标的整棵子树（名字、脚本数组）和击中框组的成员，不管它们在不在行为管理器的对象列表里（轨迹的 `scripts` 行只给列表里的对象，`oracle-trace.md` §4.4 那一段）。
3. **实体记录（W9）：** 映像、调用前读、写，按跟踪集。矩阵、标志、父、子经非懒的公共虚函数读；逆矩阵只在有效位置位时读（那时 `GetInverseWorldMatrix` 什么都不填，`CK3dEntity.cpp:2776-2787`），清着时只记位。只有盒和网格边界没有不扰动的读法，所以渲染引擎里新的**诊断访问函数**只给这两样；导出器**从不调用懒读函数**（盒、无效时的逆矩阵、网格的盒），否则它会改变引擎以后的结果。网格边界是调用前读：网格位置位时盒才有意义，位清着时只记位（门会挡）。
4. **写钩子（W9、W10），按名字列出：**
   - 渲染引擎实体：三个 `*Changed` 和它们的 keep-children 分支（直接重算子的局部矩阵、不经子的 `*Changed`）；`SetParent`（包括保持世界位置那条只重算局部的路）；`Show`；`ModifyMoveableFlags`（`SetMoveableFlags` 经它，写整个可动标志字和对象标志的显示位，`CK3dEntity.cpp:1123-1170`）；`SetCurrentMesh`（清 `UPTODATE`、调 `SetBoundingBox(NULL)`，:1202-1218）；`SetBoundingBox`（`USERBOX` 和两个盒，:3036-3058）；`UpdateBox` 和 `GetInverseWorldMatrix` 里的填缓存。`RCK3dEntity::Load` 整个算一次新映像，不是字段写。
   - CK2 组：`AddObject`、`AddObjectFront`、`InsertObjectAt`、两个 `RemoveObject`、`Clear`、`MoveObjectUp`、`MoveObjectDown`；`Load`、`PostLoad`、`CheckPreDeletion`（任何对象被删时经 `XObjectPointerArray::Check` 丢掉成员，`CKGroup.cpp:247-251`）各算一次新映像。
   - CK2 数组：`SetElementValue`、`SetElementValueFromParameter`、`SetElementStringValue` 的单元格写；结构写（加删行列、排序、打乱）算新映像。导出器链的调试计划（score、lives）从宿主经 `SetElementValue` 写 Energy 的单元格，是外面的写，也是 Get Cell / Set Cell 计分和命数路径的一个便宜的覆盖来源（那条链落地之后）。
   - 宿主：无。按键是调用前读；物理写回经 `SetWorldMatrix` → `WorldMatrixChanged`，已被覆盖。
   - **清单完整性检查**（W9、W10 的完成条件）：一个本机脚本在渲染引擎和 CK2 源码里 grep 对 `m_MoveableFlags`、`m_WorldMatrix`、`m_LocalMatrix`、`m_InverseWorldMatrix`、`m_LocalBoundingBox`、`m_WorldBoundingBox`、`m_ObjectArray`、数组行缓冲的直接写，和钩子清单比；清单外有一处写者，这一步就不算完成。
5. **按键、TT 时间（W10）：** Key Event 读的那个键的字节，作调用前读，变了才写；TT_Timer、TT Get Time 调用前后的 `m_Time`、`m_Timing`。TT 时间管理器的写者是头文件内联，挂不了钩子；在固定输入里用到它的只有这两个块（`TimeManager.h` 的 `PostProcess` 什么都不做；physics_RT 用的是 CK 自己的时间管理器，grep 过），所以调用前后值就是它的全部写记录。

钩子是必需的，不是可选的：大多数块和物理在这一轮仍由记录回答，它们对跟踪对象的写只有钩子看得到；没有钩子，“拥有”阶段的差永远到不了零。渲染管理器不加钩子（`HASMOVED` / `RESERVED2` 不比，见 W4）。

### 检查，按能做的先后

- **(a) 不扰动。** 先确认同一次运行导出两遍（开关关）逐字节相同；然后开关开时，滤掉新行，每一行旧行种和开关关时逐字节相同。差了就是导出器改变了引擎。
- **(b) 钩子完整。** 一个**本机的、用完就丢的** Python 脚本（不进仓库）只用映像和写记录维护每一族的镜像，它必须等于每一条调用前读。差了就是漏了 setter 或漏了外面的写。W9、W10 用它，不要 reCK2。W11 起，重放在“拥有、不开任何世界真块”这个模式下做同一件事，仓库里只有这一份镜像。
- **(c) 喂。** 调用前读装入状态库，块真跑：返回值和 `c` 行照旧相等，**并且它的世界写等于归给它的写记录**。前几个块的输出在轨迹里几乎不变，只比输出证明不了什么，所以比的是它读到和写出的世界值。
- **(d) 拥有。** 调用前读只比较；外面的写在它发生的地方装入。完成：没有说不清来源的差（`HASMOVED` / `RESERVED2` 屏蔽）。
- **(e) 手写测试**（新的 `tests/world_test.cpp`，表驱动，只查轨迹走不到的规则）：奇异矩阵下补丁和完整求逆不同；三层层级的传播，含 `KeepChildren` 和 `DONTUPDATEFROMPARENT`；`GetPosition` 的空和父两个分支；一个 CK_ID 一个把手（对一个实体 CK_ID 投递消息，再对同一个 CK_ID `GetTarget` 加相对父的 `GetPosition`：只有一个把手，走父分支）；对“不知道”的 CK_ID 不返回空；数组整数单元格的两种扩展（x64 上经字符串路径写负数，高半字全是 1）和字符串的拥有；世界区的 `restore` 往返（地址不变、相等）。期望值用小整数和 2 的幂构造，查的是规则，不是 VxMath 的舍入（舍入由轨迹查）。
- **(f) 故障注入**（照 f-轨迹的先例，改本机轨迹的副本，不是运行）：翻一个按键字节、挪一个成员的位置、改一个单元格、改一个局部盒、挪一个实体，重放必须在预期的调用处报差。轨迹里 Key Event 的键从不变、Nearest 的最近对象从不变、Box Box 几乎总是假、TT Extra 的逐帧路径只在部分轨迹里出现，所以这些块的“零差”要有故障注入陪着才有意义。它只证明检查会响，不证明没走到的路径对。

### 重放里的门

- `RealBlock::needs` 加位：实体、组、数组、按键、TT 时间、包围盒（`src/ck` 的行和重放 `real_kernels.hpp` 里的副本一起改；`real_kernels_ck.cpp` 的 `static_assert` 把两边绑在一起）。重放今天只检查它认得的两个位（`real.cpp:214-217`），不认得的位不挡，所以**带新位的行必须和重放认得它的那一步一起落**——这就是 W5、W6、W7 不加行的原因。
- 新的门原因：“世界没记录”（可达对象是“不知道”，包括取决于数据的：对象列单元格里的 CK_ID、组成员、TT Extra 的子树）、“世界闭包”（要写的实体的直接父或子树不全在状态库里）、“网格边界没记录”、“回调不能跑”。这些都在 `ready` 里从状态库算出来，在调用之前；调用中途对“不知道”的 `GetObject` 只是后备的致命错误。
- 路径规则写在 `ready` 里：Proximity 重心关；Set Dynamic Position **参考系为空**（带参考系时它对输入 0 的对象也走参考系的 `InverseTransform`，会懒填参考系的逆矩阵，`SetDynamicPosition.cpp:114-117`、:176）；Box Box 层级标志为 0、网格条件见 W7；数组没有参数列；TT Extra 的回调白名单。

### 之后哪些块真跑

| 在这一步之后 | 真跑（在门允许的路径上） |
|---|---|
| W2 | Proximity 倒数和关掉的调用 |
| W11 | + Proximity 测距（重心关）、Set Dynamic Position（参考系为空） |
| W12 | + Get Nearest In Group、Get Cell、Set Cell、TT_Timer、TT Get Time；Key Event（只喂，要第 8 条） |
| W13 | + Box Box Intersection |
| W15 | + TT Extra（回调白名单内） |

## 每一步都要遵守的

- 一步一轮“实现、审核、落地”，和前三轮同一套流程；每步在本机提交一次，步骤自己不推送；主会话每批之后自己重跑两种构建和重放、做隐私扫描、推送。
- 每一步先从当天的参考输出开始对；已有的轨迹上原有的真块不能多出一个差。
- 状态库这边的浮点只经世界算术接缝；手抄的浮点式子只有上面说的一处，挨着出处。
- 新的全局状态一个都不加：世界区、把手、管理器表都是每个 VM / 每个上下文的。
- 导出器的改动只在导出构建、开关后面；游戏构建不变。
- 不运行游戏导出新轨迹，除非用户允许（要用户定的第 3 条）；重放已有的轨迹和本机的故障注入副本是每一步的正常检查。重的运行钉在 E 核（逻辑 CPU 16-27）。
- 仓库里不放本机路径、玩家编号、轨迹摘录和轨迹里数出来的数目；数目进本机报告。
- 每一步的“没验证的”照实写；读者报告里没验证的，不因为合并而升级。

## 步骤

三条道并行：**甲道** reCK2 核心（W3 到 W7，只动 `src/ck`、`include/reck2/ck`、`src/state`、`include/reck2/state`、测试；今天没有别的链在改；W0 和 W14 也是核心工作，但 W0 要碰重放的类型检查、W14 碰 `src/interp`，各自和编译线争用）；**乙道** 导出器（W8 到 W10，和正在改导出器的那条链串行，落在它当前一步之后）；**丙道** 重放（W11 到 W13、W15，`tools/oracle-replay/` 正被编译线规划给 C4、C5，落在编译线当时那一步之后，必要时变基）。CMake 列表的冲突是一行级的合并冲突（x87 分支也在加行）。

```mermaid
graph TD
  W1[W1 规格和 API 表] --> W3
  W0[W0 插件参数类型] --> W2[W2 Proximity 倒数路径]
  W3[W3 世界区 对象行 参数取对象] --> W4[W4 实体变换核心]
  W3 --> W5[W5 组和数组]
  W3 --> W6[W6 TT 时间 管理器表 输入]
  W4 --> W7[W7 包围盒 盒盒相交]
  Q3{{用户: 新的导出}} --> W8
  W8[W8 导出 目标链 对象行 不扰动] --> W9[W9 导出 实体 网格边界]
  Q5{{用户: 改渲染引擎的导出补丁}} --> W9
  W9 --> W10[W10 导出 组 数组 按键 TT 时间]
  W2 --> W11
  W4 --> W11[W11 重放世界区 Proximity 测距 Set Dynamic Position]
  W9 --> W11
  W11 --> W12[W12 Nearest Get Cell Set Cell TT_Timer Key Event]
  W5 --> W12
  W6 --> W12
  W10 --> W12
  Q8{{用户: Keyboard Key 的登记源码}} -.-> W12
  W7 --> W13[W13 Box Box]
  W11 --> W13
  W4 --> W14[W14 TT Extra 的核心 场景激活 回调]
  W14 --> W15[W15 TT Extra 真跑]
  W12 --> W15
```

### W0 插件参数类型（甲道；碰重放的类型检查）

- **做什么：** 今天的重放在看块的规则之前就挡下 Proximity 和 Key Event 的每个调用：每个局部参数都算进可达的写（`real.cpp:176-178`），写的类型没登记就记“类型没登记”（:265-275，输入同理 :244-246），块的规则只在前面什么都没挡时才看（:276）。Proximity 的设置是局部 2、3，类型是 TT 工具箱登记的 Proximity、Check Axis?（`ScaleableProximity.cpp:64-65`，`TT_Toolbox_RT.cpp:34-35` 的 `RegisterNewFlags`）；`src/ck/types.cpp` 明说插件登记的类型不在表里。这一步照 n1-handles 的规则（一行登记只能由源码写出来、轨迹的类型行只用来对照）在 `types.cpp` 加前几个块读写的插件类型：先列出 W2、W11 到 W15 那些块每个参数的类型，凡是插件登记的、登记源码在固定提交的输入里的，照源码登记。Key Event 的 Keyboard Key 由输入管理器的参数登记源码登记（实验树里的 SDL 输入管理器），不在四份固定输入里：要用户定的第 8 条。
- **下标：** 新行的类型下标会和 CK 的不同（CK 的下标取决于插件载入次序；H8 已经有从第一个没登记的渲染引擎类起的漂移），而有下标的类型行下标不同今天是重放的问题（`replay.cpp:445-467`）。步骤开头读 `check_type` 和 `index_of` 今天怎样对待 H8 的漂移，新行照同一规则；若要改报告方式（例如插件类型的下标差按名字计数、不算问题），由主会话定，参考输出的变化写进这一步的报告。
- **完成：** 这些类型不再出现在“类型没登记”的原因里；已有轨迹上原有的真块零差；没有新增问题，或新增的只是主会话定下的那一种计数。
- **证伪：** 去掉 Proximity 那两个类型的一行，Proximity 真调用数回到零（W2 落地之后才能做；W0 自己的落地只能用“这些类型不再出现在门原因里”这一条查）。
- **没验证的：** Keyboard Key（第 8 条）；别的插件类型的行和 Ballanced 是否逐字段相同（轨迹的类型行对照的那部分除外）。
- **依赖：** 无（甲道今天能开始的第一件，但落地要在编译线当时碰重放的那一步之后：编译线此刻正在改 `replay.cpp`）。
- **文件：** `src/ck/types.cpp`；可能 `tools/oracle-replay/replay.cpp` 的 `check_type`（一处）。

### W1 规格和 API 表（只有文档；主会话做）

- **做什么：** `docs/spec/graph-bytecode.md` §8 加一节“世界区”：每一族的记录布局、CK_ID 的三种状态、喂和拥有、快照规则、写进规格的 N6 约定（含“动过的实体”表的逐项规则）、物理接口；§9 指过去。`docs/spec/ck-api-map.tsv` 给前几个块调用的每个成员加一行：API 类别、族、记录字段，填缓存的读标成第 2 类，第 4 类那几行标出钉住的期限，砍掉的成员标“致命，理由”。世界记录的行种名字在这里定（`oracle-trace.md` 的那一节由 W8 写）。
- **完成：** 读者“积木块”报告每个块表里的每个调用，要么有一行，要么有一条“致命，理由”。
- **证伪：** 一个脚本 grep 那几个块源码里调用的成员名，和表比，缺一个就不算完成。
- **没验证的：** 什么都没运行。
- **依赖：** 这份计划被采纳。
- **文件：** `docs/spec/graph-bytecode.md`、`docs/spec/ck-api-map.tsv`。

### W2 Proximity 的倒数路径真跑（不要世界）

- **做什么：** 原样编 `TT_Toolbox_RT/Behaviors/ScaleableProximity.cpp`；加一行 `RealBlocks`，`ready` 只读状态库：输入 1 激活（关掉，立刻返回），**或** 局部 1 是至少为 2 的整数（倒数，`--lastCheck > 0` 在任何实体读之前返回；源码 :104-124）。输入 0 激活时它只写局部 0 再往下走，规则不用管它。`GetInputParameterObject` 今天连桩都没有（未定义），给一个中止的定义让这个文件能链上；测距路径用到的别的成员在步骤开头数。
- **完成：** 已有的每份轨迹、两种构建，规则放行的每个调用真跑、零差；真跑和回答的调用数只进本机报告，而且真跑数大于零（W0 生效的证据）。
- **证伪：** 把规则放宽成“局部 1 至少为 1”：测距路径的调用就会碰到中止的成员，必须中止，不能通过。被放行的调用写了局部 0、1 和输入以外的东西，会在 `c` 行上显出来。
- **没验证的：** 测距路径；没录过的关卡里规则是否同样成立；有没有实例接了非默认的函数。
- **依赖：** W0。只加 `ready` 的行不用改重放（`real_kernels_ck.cpp` 从行里抄 `ready`、`needs`、`own_state`、`state_from_load`，已核对）。
- **文件：** `src/ck/blocks.cpp`、`src/ck/CMakeLists.txt`、`src/ck/behavior.cpp` 或 `fatal_stubs.cpp`、`src/ck/inline_check.cmake`（新源码用了列出的内联成员时）。

### W3 世界区、对象行、参数取对象（不动重放）

- **做什么：** `state::Store` 里的世界区（只在末尾增长的记录、按 CK_ID 的索引、三种状态、自己的拷贝和 `==`、`restore`）；对象行（含脚本数组）；`Context` 里按对象行的类建的世界把手（取代 `WorldObjectHandle`，没有世界记录时照 H9 不变，保留上一帧消息和等消息计数）；字段规则下的 `m_ID`、`m_Name`、显示位，`inline_check` 加 `IsVisible`、`IsHierarchicallyHide`；`GetObject`、`CKIsChildClassOf`、`GetClassID`、`GetName`、`GetTarget`、`TypeToClassID`、参数取对象的成员、`GetValueObject`；一个世界输入的入口（一组函数，W11 之前只给测试用）。
- **完成：** 手写测试 (e) 里对象那几项：一个 CK_ID 一个把手；“确知没有”返回空、“不知道”不返回空；目标和输入是不同对象时各自取对；`restore` 往返保持地址和相等；装入更多记录后交出的引用不动。已有轨迹在两种构建下逐字节相同。
- **证伪：** 让 `GetTarget` 读第一个输入参数而不是目标参数，那个测试必须失败；让 `restore` 漏掉世界区，往返测试必须失败；让消息投递先建一个普通把手，“一个把手”测试必须失败。
- **没验证的：** 真数据上的世界状态（还没装入）；正在删除的对象上 `GetObject` 是否和 CK 一样（这一轮没有删除）。`CK3dEntity.h` 有 86 个 `CK_PURE` 成员、`CKRenderObject.h` 有 13 个纯虚函数（数过），这一步给它们中止的定义。
- **依赖：** W1。
- **文件：** 新的 `include/reck2/state/world.hpp`、`src/state/world.cpp`；`store.hpp`、`store.cpp`、`src/ck/handles.hpp`、`context.cpp`、`include/reck2/ck/context.hpp`、`objects.cpp`、`behavior.cpp`、`parameter.cpp`、`fatal_stubs.cpp`、`inline_check.cmake`、测试、CMake 列表（各一行）。

- W1、W3 的结果和主会话的裁定（2026-12-21；W1 `7e1b727`、W3 `bb4b1c4`，主会话自己重建三种构建、重放过，输出和参考逐字节相同）：
  - `CK3dEntity` 的纯虚成员和 `CKRenderObject` 的纯虚成员“调到就报错”的定义挪到 W4 做（W3 还不建实体把手），接受。
  - `IsVisible`、`IsHierarchicallyHide` 不加进内联检查的名单：世界把手保留显示位，加了会禁掉正确的读，接受；计划 W3 一节里那句以此为准。
  - 世界区用 `std::map`（节点不动，行不删），行的类和名字是它的身份，一旦设定不改；这一轮不支持改名，接受。

### W4 实体变换核心（不动重放）

- **做什么：** 实体记录；实体把手类（只有前几个块要的成员，其余一张致命清单；`inline_check.cmake` 给世界类加清单）；上面列的读、写、三个传播函数、逆矩阵懒填和增量补丁、`Show`；`HASMOVED` 照源码置位，比较时屏蔽；世界算术接缝（钉住的 VxMath 矩阵源码按导出构建的选项编进来）；接缝导出一个编译期常量“这次构建走 SSE 分支”（`VX_SIMD_SSE` 有没有定义）。没走 SSE 分支的构建（非 x86、x87）照常编过，但所有带世界需求位的行在门里挡下（门原因“算术分支不同”），而不是悄悄出差；一个测试断言 CI 的两种 x86-64 构建（Windows x64、Linux）走 SSE 分支（`ci.yml` 里只有这两种平台，已读）。
- **完成：** 手写测试 (e) 里实体那几项全过。
- **证伪：** 把增量补丁换成完整求逆，奇异矩阵那个测试必须失败；把传播也做进 `DONTUPDATEFROMPARENT` 的子，层级测试必须失败；递归只走一层（孙不更新），三层层级测试必须失败。子的次序不在证伪里：兄弟之间不互相读，次序只影响“动过的实体”表和钩子行的次序，不影响值。
- **没验证的：** 接缝编出来的补丁式子和导出构建里渲染引擎编出来的是否同样舍入（W11 才查）；前几个块以外的 setter；`RCK3dEntity::Load` 载入时的标志；x87。
- **依赖：** W3；要用户定的第 6 条（没有回答时照“从事实写”做）。
- **文件：** 新的 `src/ck/entity.cpp`、`src/ck/world_math.cpp`；`src/state/world.*`、`src/ck/CMakeLists.txt`（VxMath 源码）、`fatal_stubs.cpp`、`inline_check.cmake`、测试。

### W5 组和数组（不动重放）

- **做什么：** 组记录和 `CKGroup` 把手；数组记录（CK 布局、完整字、世界区拥有的字符串）和 `CKDataArray` 把手（上面列的成员，含 `GetParameterClassID`）。不加 `RealBlocks` 行（理由见“重放里的门”：重放不认得的需求位不挡）。
- **完成：** 手写测试：组的次序和并列；两种整数扩展；字符串覆盖、`restore` 深拷贝、按内容相等；写排序列清缓存。已有轨迹逐字节相同。
- **证伪：** 成员次序倒过来，并列测试必须失败；字符串路径改成零扩展，扩展测试必须失败；漏掉清排序缓存，排序列测试必须失败。
- **没验证的：** 排序、查找、打乱；参数列。
- **依赖：** W3。
- **文件：** 新的 `src/ck/group.cpp`、`src/ck/array.cpp`；`src/state/world.*`、`fatal_stubs.cpp`、测试。

- W4、W5 的结果和主会话的裁定（2026-12-21；W4 `26fbd17`、W5 `4baa0f8`，主会话自己重建三种构建、重放过，输出和参考逐字节相同）：
  - 以规格 §8.6 为准，计划里几处说法按实现时核对的事实更正：`CK3dEntity` 的纯虚成员是 83 个声明加 3 行宏，不是 86 个；导出构建的 VxMath 是静态库、走 SSE 那一级；网格的 CK_ID 和蒙皮位放在 W7；传播只写了 `WorldPositionChanged` 和 `LocalMatrixChanged`，`WorldMatrixChanged` 放到 N6。
  - 世界算术接缝（`world_math`）里只有一处照源码手写的浮点表达式（逆矩阵平移的修补），x86-64 的构建在编译时断言走 SSE 那一支；这道门在 W11 用上。
  - 内联检查加了六个读世界把手不保存的标志位的成员，接受。

### W6 TT 时间管理器、管理器表、输入管理器（不动重放）

- **做什么：** 每个 VM 的管理器表、`RegisterNewManager`、`GetManagerByGuid`；`CKBaseManager` 的构造析构；`TimeManager.cpp` 原样编，状态库是两个字段的主人，`Context` 前写后读；只有 `IsKeyDown` 的输入管理器。Key Event、TT_Timer、TT Get Time 的行在 W12 加。
- **完成：** 手写测试：手动驱动的 TT_Timer 序列（重置、播放、暂停、流逝）和源码一致；`restore` 回到之前的 `m_Time`；未登记的 GUID 返回空。已有轨迹逐字节相同。
- **证伪：** 把 `m_Time` 的流逝放在 `m_Timing` 为假时也加，序列测试必须失败；让调用之后不读回，`restore` 测试必须失败。
- **没验证的：** 真数据（轨迹里按键从不变）；CK 的 `RegisterNewManager` 里 reCK2 不做的部分（排序表、`OnCKInit`）有没有块依赖。
- **依赖：** W3。
- **文件：** 新的 `src/ck/input.cpp`、`src/ck/managers.cpp`；`src/ck/CMakeLists.txt`（TT 源码）、`context.cpp`、`fatal_stubs.cpp`、测试。

### W7 包围盒和盒盒相交（不动重放）

- **做什么：** 网格行的输入接口（世界输入实现）；`UpdateBox`、`GetBoundingBox`；碰撞子集登记到碰撞管理器的 GUID；`VxIntersect_BoxBox.cpp` 和它链接要的五个文件（一共六个）进外来源码库；照导出构建的链接方式定分派表，写进 `src/ck/CMakeLists.txt` 的注释，替换那句没核实的话。Box Box 的行在 W13 加。
- **完成：** 手写测试：`UpdateBox` 的四种情形（`USERBOX`、有网格且位置位、有网格且实体 `UPTODATE` 清着、无网格）；`OBBOBB` 在接触、分开、转过的盒对上的结果；分派表的选择有一句出处（导出构建的哪个文件、哪一行）。
- **证伪：** 碰撞子集里把局部盒和世界盒对调，转过的盒对那个测试必须失败。
- **没验证的：** 插件源码能否原样链上；层级盒；角色；蒙皮；粒子写的用户盒。
- **依赖：** W4。
- **文件：** 新的 `src/ck/collision.cpp`；`src/ck/entity.cpp`、`src/state/world.*`、`src/ck/CMakeLists.txt`、`fatal_stubs.cpp`、测试。

- W7 的结果和主会话的裁定（2026-12-22；W7 `26a2475`，合并主线之后重建两种构建，已有轨迹的重放输出和参考逐字节相同）：
  - 主会话逐行对过 `UpdateBox`、`GetBoundingBox`、`BoxBoxIntersection` 和源码，一致。`RCKSprite3D`、`RCKGrid` 自己重写了 `UpdateBox`，`RCKPlace`、`RCKCharacter` 重写了 `GetBoundingBox`；实体把手只给类正好是 3D 实体或 3D 物体的对象，所以它们进不来。
  - 碰撞插件没有原样编，照源码写了用到的那一种情形，接受：它没有浮点式子。
  - 还没有拿真实数据比过：轨迹里没有盒和网格的记录，要等 W8 到 W11，由 W13 比。

### 从哪里导出（用户 2026-12-22 定）

用户对“可以加记录代码并重新导出轨迹吗”的回答：“可以，而且从x87版导出”。所以 W8 到 W10 的实验树是 BallanceMMO 的 `x87-soft` 分支（`ba5ba279`，和已有的三份 x87 轨迹同一个提交；远端多一个提交，只改 IVP 撞击次数的上限，这次不取，记着），不是导出可移植轨迹的那一棵。带来四件事：

- **那棵树只有一部分是原版的算术。** `VX_X87_GAME` 管 physics_RT、TT Set Dynamic Position、`CK2_3D` 的几个函数、`Vx3DInverseMatrix` 和 `Vx3DMatrixFromEulerAngles`。矩阵相乘、矩阵乘向量、包围盒的变换、`OBBOBB` 仍是钉住的 VxMath；它们和原版不全相同（包围盒变换的求和次序、相乘的第 4 列零的符号，见 x87 线的计划）。所以这些轨迹是目前最接近原版的，但不等于原版。
- **W8 到 W10 自己的检查和算术无关**（不扰动、钩子完整都是搬运和比较），不受影响。
- **W11 起，要拿 x87 线的 x87 构建（它的 X2）来对**：可移植构建的求逆和 Set Dynamic Position 在这些轨迹上本来就会不同。那棵树还用钉住算法的几个函数，差异要逐个函数说清，不能放宽比较；到时先定是把那几个函数也换进实验树，还是在重放里按函数归类。
- **轨迹要带算术的状态：** 文件头写明这棵树是哪种算术；x87 精度（`IVP_X87_Control::current()`）的初值和每次改变写成记录，落在改变发生的地方（第一个凸包在 Physicalize 的调用里建，是一帧中间）。放在 W9。

场景：第 1 关、带调试计划的第 1 关、一份 TAS（有真的按键输入）。公测回放是可移植构建录的，在这棵树上会走岔，不用。

### W8 导出：目标链、对象行、开关、不扰动检查

- **做什么：** 上面导出器第 1、2 项（对象行此时覆盖所有者、目标、消息两端、对象参数值）；世界记录开关（默认关）；`oracle-trace.md` 加世界记录那一节；`check_trace.py` 认得新行，并检查“对象行在第一次用到之前”；重放解析并计数新行（只计数）。
- **完成：** 重新导出已有场景后，检查 (a) 通过；每个 Get Cell 和 Set Dynamic Position 调用都说出目标；每个被用到的 CK_ID 在第一次用到之前有对象行；已有重放仍然零差。
- **证伪：** 留下一个没解出的目标；旧行种有一行不同；把一个所有者的对象行挪到它的第一个 `msg` 行之后，`check_trace.py` 必须报错。
- **没验证的：** 不同机器上导出是否确定。
- **依赖：** 正在改导出器的那条链的当前一步落地；编译线当时在重放上的那一步落地（这里改 `trace_lines.*`）；要用户定的第 3 条（新的导出）。
- **文件：** `tools/oracle/CKDiagOracle.cpp`、`check_trace.py`、`run_trace.ps1`（若要传开关）、`docs/spec/oracle-trace.md`、重放的行解析（`trace_lines.*`）。

### W9 导出：实体、网格边界、TT Extra 的可达

- **做什么：** `apply_oracle_trace.py` 加渲染引擎这个补丁目标（它今天补 CK2、宿主文件，导出器链上还加了 physics_world；都不碰渲染引擎，已核对）：只给盒和网格边界的诊断访问函数、上面列的实体写钩子；按可达表（Proximity、Set Dynamic Position、Nearest 的参考系、Box Box、TT Extra 的目标子树和它们的脚本数组）加闭包（直接父、子树）写实体和网格行的映像、调用前读、写记录；本机检查 (b) 的实体部分；钩子清单完整性检查的实体部分。
- **完成：** 重新导出后检查 (a)、(b) 都通过；清单完整性检查在渲染引擎实体源码上没有清单外的写者。
- **证伪：** 在一次草稿导出里去掉 `WorldPositionChanged` 的钩子，(b) 必须报差。在草稿导出里让导出器调 `GetBoundingBox`：如果缓存有影响，(a) 应该报差；这一条是观察，不是通过条件，没报差就记下“这次运行对懒缓存扰动没有证据”。
- **没验证的：** 清单外、又没有被 grep 抓到的写法（经指针别名写字段）；导出运行加载的就是带钩子的那个渲染引擎构建（推断，要对二进制核一次）；经 `const_cast` 写返回的矩阵引用（积木块源码里按搜过的写法没有找到）。
- **依赖：** W8；要用户定的第 5 条（给渲染引擎加导出补丁）。
- **文件：** `tools/oracle/apply_oracle_trace.py`、`CKDiagOracle.cpp`、`docs/spec/oracle-trace.md`；实验树里渲染引擎的实体源码（只经补丁、只在导出构建）。本机检查脚本不进仓库。

### W10 导出：组、数组、按键、TT 时间

- **做什么：** CK2 的 `CKGroup`、`CKDataArray` 写钩子（上面按名字列的）；对象列单元格值和组成员的对象行；对应的映像、读、写记录；按键的调用前读；TT 时间的调用前后值；检查 (b) 和清单完整性检查扩到这几族。
- **完成：** 重新导出后 (a)、(b) 通过；清单完整性检查在 `CKGroup.cpp`、`CKDataArray.cpp` 上没有清单外的写者。
- **证伪：** 草稿导出里去掉 `SetElementValue` 的钩子，(b) 必须报差（若导出器链的调试计划已落地，它的 Energy 写正好会碰到）。
- **没验证的：** 没有跟踪块碰到的数组成员（排序、打乱、查找）的钩子，列在规格里。
- **依赖：** W9（同一个导出器文件，串行）。也可以和 W9 合成一轮，若那一轮有余量。
- **文件：** `apply_oracle_trace.py`、`CKDiagOracle.cpp`、`oracle-trace.md`。

### W11 重放里的世界区；Proximity 测距、Set Dynamic Position 真跑

- **做什么：** 重放把世界记录装进状态库的世界区（对象行、映像、外面的写、回答的调用的写）；喂和拥有两种检查，加“拥有、不开任何世界真块”的模式（取代本机检查 (b)）；实体的需求位（`src/ck` 和重放的副本一起）和门原因；Proximity 的行换上带实体位的规则、Set Dynamic Position 的新行（参考系为空）；`world:` 计数行（只进本机报告）。实体族先喂、后拥有。
- **完成：** 重新导出的轨迹上，这两个块的每个真调用在 (c)、(d) 下零差，包括调用后被移动的实体和它的子的矩阵、标志（屏蔽两位）、逆矩阵和有效位；实体族在拥有阶段没有说不清来源的差。
- **证伪：** 跳过物理的外面的写，Proximity 的距离输出在它会变的那份轨迹上必须出差；挪一个实体的故障注入必须在预期调用处报差。
- **没验证的：** Set Dynamic Position 的参考系分支（门挡住）；移动的目标在关卡里是什么；`KeepChildren` 在真数据上。
- **依赖：** W2、W4、W9；x87 线的 X2（x87 构建）；编译线当时在重放上的那一步落地。
- **文件：** `tools/oracle-replay/`（`real_kernels*`、`real.cpp`、`replay.*`、`trace_lines.*`、新的世界记录装入文件）、`include/reck2/ck/blocks.hpp`、`src/ck/blocks.cpp`。

### W12 Nearest、Get Cell、Set Cell、TT_Timer、Key Event 真跑

- **做什么：** 组、数组、按键、TT 时间的需求位和记录装入、检查；Nearest（门：每个成员不是“不知道”）、Get Cell（门：对象列的单元格值不是“不知道”）、Set Cell、TT_Timer、TT Get Time 的行；Key Event 的行在第 8 条回答之后；这几族先喂后拥有（按键只喂）。
- **完成：** 重新导出的轨迹上这几个块的真调用零差；组、数组、TT 时间在拥有阶段没有说不清来源的差；Gameplay_Energy 稳态帧和计分帧里除 2D Text 以外都真跑的执行次数报在本机，不为零。
- **证伪：** 挪一个成员位置、改一个单元格、（有 Key Event 时）翻一个按键位的故障注入，各自在预期调用处报差（Key Event 和 Nearest 的输出在轨迹里从不变，所以这些是必需的）；把一个组成员的对象行改成“不知道”，Nearest 的调用必须被门挡下，而不是悄悄换了最近对象。
- **没验证的：** 真按键（要用户定的第 3 条里的新录制）；参数列；被不真跑的块以记录之外的方式改的数组。
- **依赖：** W5、W6、W10、W11；Key Event 另要 W0 和第 8 条。
- **文件：** 重放文件、`src/ck/blocks.cpp`。交给编译线一件事：`src/lean/signatures.cpp` 里把数组和管理器效果算作“不算”的那几行（Get Cell、Set Cell、TT_Timer），在这些状态进库之后要重看；这是编译线的活，这里只标出。

### W13 Box Box 真跑

- **做什么：** 包围盒的需求位和网格行装入（只喂）；Box Box 的行（层级标志 0、W7 的网格条件），先喂后拥有（网格行除外）。
- **完成：** 重新导出的轨迹上 Box Box 真调用零差，包括盒缓存和它们的位；门挡下的次数按原因进本机报告。
- **证伪：** 改一个局部盒的故障注入让结果在预期调用处翻转；把一个网格位改成清着，那次调用必须被门挡下。
- **没验证的：** 结果少有翻转以外的几何（手写测试管）；网格位清着的调用（由记录回答）。
- **依赖：** W7、W11。
- **文件：** 重放文件、`src/ck/blocks.cpp`。

### W14 TT Extra 的核心：块发起的场景激活和回调（不动重放）

- **做什么：** 只做 `Extra.cpp` 碰到的：`CKContext::GetCurrentScene`；`CKScene::Activate` / `DeActivate`（脚本和对象：场景描述的 ACTIVE 位、下一帧表、`RESETNEXTFRAME`、`IsActiveInCurrentScene`）；`CallSubBehaviorsCallbackFunction`（同步，经 `call_callback`）；`CKBehavior::Activate` 对另一个脚本；`CKBeObject::GetScript`、`GetScriptCount` 读对象行；行为管理器的状态和下一帧表搬进世界区。`AddObject`、`SetPriority` 的重排、带墓碑的 `SequenceDeleted`、`ActivateBeObject` 带重置的 `Load` 不做。
- **完成：** 手写测试：对一个在当前场景里激活的对象 `DeActivate` 清 ACTIVE 位、请求下一帧移除、在返回之前对它的每个脚本的子行为发 `DEACTIVATESCRIPT`（钉住的 CK2 `CKScene.cpp` 224-311）；`Activate(FALSE, FALSE)` 在标志字为 0 时先 `Reset`（`CKBehavior.cpp` 1204-1211）；`restore` 往返覆盖行为管理器状态（让下一帧表长大的测试）。已有轨迹在两种构建下逐字节相同。
- **证伪：** 让 `restore` 漏掉下一帧表，长表的往返测试必须失败；把回调改成下一帧再发，回调次序的测试必须失败。
- **没验证的：** 真数据（W15）；回调本身除标志外的效果；R2（一个对象同一帧净零的激活请求）。
- **依赖：** W4（`Show` 在 W4）。
- **文件：** `src/interp/manager.*`、`src/interp/interpreter.*`（和编译线争用；改动留在 `request_activation` 旁边、`execute` 之外）、`src/state/world.*`、`src/ck/entity.cpp`、`objects.cpp`、`behavior.cpp`、`context.cpp`、`fatal_stubs.cpp`、测试。

### W15 TT Extra 真跑

- **做什么：** 编 `TT_Gravity_RT/Behaviors/Extra.cpp`；TT Extra 的行：`own_state` 规则（不带 `state_from_load`）、`FrameTime`、可达门（子树、击中框组成员不是“不知道”）、回调白名单门；它碰到的 `GetChild`、`GetChildrenCount`、`GetName` 已在 W3、W4；重放比较它的场景 `flag` 行和小球的写。步骤开头从程序里数出那些球框、击中框脚本里带两个回调位的子行为是哪些原型（本机），据此定白名单要不要多收一个原型。
- **完成：** TT Extra 跑逐帧路径的那份轨迹上，门放行的真调用零差，包括六个小球的调用后矩阵、显示位，以及它的激活产生的 `flag ... scene` 行；门挡下的次数按原因报在本机。若回调门挡下了每一个调用，照实写“这一步没有真调用”，不算完成，回来问是扩白名单还是停。
- **证伪：** 把相对目标的 `SetPosition` 换成世界的 `SetPosition`，小球矩阵必须出差；挪一个小球的故障注入让 `Hit` 在预期调用处变；从白名单里拿掉 TT Extra 自己，停用路径上的调用必须被门挡下。
- **没验证的：** `DELETE` / `DETACH` 回调里的 `ResetExtra`；堆表的回滚；那份轨迹是否从这些实例的 `Initialize` 之前开始（否则门拒绝每个调用）；隐藏和显示路径在那份轨迹之外。
- **依赖：** W11、W12（击中框的组）、W14。
- **文件：** `src/ck/blocks.cpp`、`src/ck/CMakeLists.txt`、`fatal_stubs.cpp`、重放文件。

## 怎么跑

- 建议的批次：甲道 W0（落地等编译线当时碰重放的那一步）、W3，W2 加 W4，W5 加 W6，W7，W14；乙道 W8，W9 加 W10；丙道 W11，W12，W13，W15。甲道的 W3 到 W7 今天就能开始，不等任何回答（W4 的“没有回答时”也能做）；W14 落在编译线当时碰 `interpreter.*` 的那一步之后。
- 甲道每步的完成线只用已有的轨迹和手写测试；乙道每步要一次重新导出（等用户）；丙道要重新导出的轨迹。
- 重新导出、重放和故障注入的计数都进本机报告；仓库里只有规则和结论。

## 这一轮不验证的

- 不靠轨迹运行任何根；没有记录时状态库从哪里得到初始世界（从关卡文件建世界是以后的事）。
- 计算的消息投递；CK_ID 按 CK 顺序分配和回收（重放用轨迹的编号）；属性；随机数状态；进程级的 `CKDataArray` 静态量。
- 轨迹走不到的路径在真数据上：参考系分支、层级盒、角色、蒙皮、重心路径、真按键、结构编辑、参数列、`KeepChildren`、网格位清着的盒。手写测试只查规则，砍掉的成员连规则都不查。
- `HASMOVED` / `RESERVED2`（屏蔽）。
- x87 算术（要用户定的第 1 条）；和零售版的对照；导出构建以外的 C 运行库给超越函数的结果。
- 管理器之间的次序（哈希次序）；CK 的 `RegisterNewManager` 里 reCK2 不做的部分。
- 物理接口的网格那一半；物理写回在帧里的位置。
- 快照的速度；堆状态原型（TT Extra 的表）的快照；多个 VM 同时跑原样的块（块自己带全局量）。
- TT Extra 的回调白名单之外的回调；回调门会不会挡下所有调用（W15 开头数）。
- 渲染引擎改成读状态库（N6）。

## 三份方案不一样的地方，为什么这样选

1. **世界状态放在 `Store` 里面还是旁边。** 选里面：`restore`、`==` 覆盖它（世界区要自己定义拷贝和 `==`，因为有字符串），`src/state` 没有别的链在改，旁边要动正在争用的 `vm.hpp`。H9 的世界对象在 W3 换成按类建的世界把手；行为管理器的状态到第一个需要它可恢复的步骤（W14）再搬。
2. **验证来源。** 选导出记录加手写测试加故障注入；金标准工具交给用户（第 4 条），默认先不做；完成线照实写成三层。手写测试缩成一组表驱动的、只查轨迹走不到的规则（审核：不要用太多测试拖累验证流程）。
3. **钩子是不是必需。** 选必需：大多数块和物理在这一轮仍由记录回答，没有钩子，拥有阶段的差到不了零。钩子按名字列出，并用 grep 对字段的直接写检查清单完整。
4. **初始世界：开头整个倒出来，还是第一次跟踪时写映像并闭包。** 选跟踪集加闭包，闭包只到直接父和子树。代价是每个原型一张可达表（含取决于数据的对象）和“世界没记录”“世界闭包”两个门原因。
5. **次序：实体先还是组、数组先。** reCK2 这边并行做；导出器那边实体排在组、数组前面，因为它是关键路径；导出器先用最小的 W8 证明自己。
6. **Proximity 倒数的规则。** 照源码（:104-124）用“输入 1 激活，或者局部 1 至少为 2”。
7. **奇异矩阵那个证伪。** x86 和 x64 构建里内联走 SSE 分支；SSE 分支的 `VxSIMDInverseAffineMatrix` 同样在 `|det| < EPSILON` 时给单位阵，所以这个证伪在两条分支上都成立。两条分支的非奇异结果**不**逐位相同（标量分支用 `double` 的倒数、最后舍入一次；SSE 分支乘 `float(1/det)`，`VxMatrix.inl` 338-360 对 991 起），所以接缝导出“走 SSE 分支”的编译期常量，没走的构建在门里挡下世界块。
8. **范围。** 只做前几个块要的；其余进第二部分，由用户定（第 2 条）。
9. **结构版本计数器、预留的属性布局、渲染通知接口。** 去掉：这一轮没有读它们的人。渲染通知只写进 N6 的约定。同样的理由，草稿二砍掉了 `GetPosition` 第三个分支、`InverseTransform`、`SetWorldMatrix` / `SetLocalMatrix`、重心路径、帧点和 `HASMOVED` 循环、钉住的按键数组和 `GetKeyboardState`、仓库里的第二份镜像。
10. **世界算术接缝是一个单元还是每个 VM 的函数表。** 选一个单元、普通函数，理由是编译选项（和导出构建一样、不许 FMA）；x87 是构建变体，而且要换所有外来单元的 VxMath，函数表没有用处。
11. **变换代码怎样从渲染引擎取。** 默认照事实写；逐位需要的那一处式子保留运算次序；许可证的事交给用户（第 6 条）。
12. **渲染引擎什么时候改。** 这一轮只写约定，改动放到 N6；它和设计 §11 的字面不同，所以仍交给用户（第 7 条）。
13. **TT Extra 一步还是两步。** 拆成核心（W14）和重放（W15），让每一轮只碰一条争用的道。
14. **TT Extra 的同步回调：门还是深度标记。** 两份审核各给了一种。选门（白名单）为主：真调用里的回调全由 reCK2 跑，检查 (c) 不用改；深度标记只帮诊断，等 W15 真出现说不清的差再加。

## 已经核对的事实（2026-12-21）

- reCK2 main 在 `75b4bec`；它的工作树里有编译线正在做、没提交的改动（`src/lean`、`tools/oracle-replay` 的 `replay.cpp` / `replay.hpp` / `main.cpp` 等、顶层和 `tools` 的 CMake 列表），所以这里的行号一律按 HEAD 读，W0 要改的 `replay.cpp` 正在被改；导出器链的工作树在 `1e4fbcc`、x87 分支在 `5779f84`（两条都在动，`git worktree list`；草稿一和一份审核里的提交号已过时）。
- 导出器链上的 `apply_oracle_trace.py` 补 CK2、宿主文件，并加了 physics_world 的处理；不碰渲染引擎（在那个分支上 grep 过）。那条链的调试计划经 `CKDataArray::SetElementValue` 从宿主写 Energy 的单元格（`git diff main...t3-debug-plan`）。
- x87 分支 `docs/spec/x87-ops.md` :76、:78（行号已移动）：超越函数指令和 C 运行库函数（包括 `_CIpow`）还没做，等项目所有者决定。TT Extra 经 `Vx3DMatrixFromRotation` 用 `cosf`、`sinf`，Proximity 用 `powf`。
- 重放的门：`real.cpp` 176-178（局部算写）、244-246 和 265-275（没登记的类型）、:276（块规则最后看）、214-217（只检查两个认得的需求位）；`replay.cpp` 445-467（类型下标不同是问题）。`src/ck/types.cpp` 头注释：插件登记的类型不在表里。
- 插件类型：Proximity、Check Axis? 由钉住的 `TT_Toolbox_RT.cpp:34-35` 登记；Keyboard Key 由实验树里 SDL 输入管理器的参数登记源码登记，不在四份固定输入里。
- 把手：`context.cpp:531-538`（第一次问到就建普通 `CKBeObject` 把手）、`handles.hpp` 的 `WorldObjectHandle`；钉住的 CK2 `CKBehavior.cpp:136-139`（无目标参数时 `GetTarget` 返回所有者）；渲染引擎 `GetPosition` 用指针比较父（`CK3dEntity.cpp:1486-1492`）。
- 取决于数据的可达：`ArrayGetElement.cpp:132-141`（对象列：`GetObject` 加 `CKIsChildClassOf`，不是就写 0）；`GetNearestInGroup.cpp:95-113`；`Extra.cpp:147-175`（第一个前缀匹配的直接子）。
- 逆矩阵懒填：`GetInverseWorldMatrix` 只在有效位清着时置位并求逆（`CK3dEntity.cpp:2776-2787`，已读）；`SetPosition` 有参考系时一律 `ref->Transform`（:1455 起，已读）。
- 网格懒填：`CKMesh.cpp:967-989`、`VertexMove` :619-623；`UpdateBox` `CK3dEntity.cpp:2995-3026`（蒙皮合并、无网格分支只拷贝）。
- 回调：钉住的 CK2 `CKScene.cpp` 224-311；`Extra.cpp:974-983`；`GeneralParticleSystem.cpp:459-462`；reCK2 `context.cpp` 458-462、491-494；`fatal_stubs.cpp` :183（`TypeToClassID`）、:185（`IsActiveInCurrentScene`）、:186（`GetScript`）。
- “动过的实体”表：`RCKRenderManager.h:78`、`CKRenderManager.cpp` 340-351、822-838；`Load` 经 `SetMoveableFlags` 清位（`CK3dEntity.cpp` 150-165 一带）；`ModifyMoveableFlags` :1146-1170。列出的九个块没有一个读可动标志（grep，Proximity 的两处是 `GetBaryCenter`）。
- Set Dynamic Position：带参考系时对输入 0 的对象也走参考系（`SetDynamicPosition.cpp:114-117`、:176）；读 `DeltaTime`（:151）。
- 数组：`CKDataArray.cpp` 575-583、626-632（零扩展）、:710（符号扩展，`atoi`）、595-596（写排序列清 `m_Order`）。
- TT 时间：`TimeManager.cpp:3-8`（构造调 `RegisterNewManager`）；`Timer.cpp:95-96`（`DeltaTime`）；CK2 `CKContext.cpp:657-662`（未知 GUID 返回空）、748-760。Key Event 只调 `IsKeyDown`（`KeyEvent.cpp:108`）。
- VxMath：reCK2 的头文件目标只定义 `CK_LIB VX_LIB WIN32 _WINDOWS`，没有 SIMDe；`VxSIMD.h` 在非 x86 且没有 SIMDe 时不定义 `VX_SIMD_SSE`；标量和 SSE 的求逆算术不同（`VxMatrix.inl` 338-360、991 起）。`VxIntersect_BoxBox.cpp:100-114` 调另外四个重建函数；`InitVxMath` 由 Windows DLL 的 `DllMain` 调（`VxMath.cpp` 247-251、963-977，`!defined(VX_LIB)` 时）。导出构建的 VxMath 是 DLL 还是静态没查。
- 无渲染的引擎有渲染管理器（headless 引擎启动时检查它）；物理经 `SetWorldMatrix` 写回（`CKIpionManager.cpp:1543`）。
- `CK3dEntity.h` 86 个 `CK_PURE`，`CKRenderObject.h` 13 个纯虚函数（grep 计数）。
- 渲染引擎在实验树里有自己的 Apache-2.0 许可证，reCK2 是 BSD-3-Clause。
- 下面这些按审核给的出处采纳，这里没有逐行重读：`CKGroup.cpp` 其余写者的行号、`SetBoundingBox` :3036-3058、`UpdateBoundingVolumes` :2557-2611、`*Changed` 读直接父的那几行、`CKBehavior.cpp:150`、渲染引擎的补丁式子行号、`oracle-trace.md` §4.4 的 `scripts` 行范围（只读了规格里那一段的文字）。其余引自五份读者报告，带着它们的 [v] / [i] 标记。

## 风险

- **逆矩阵是历史。** 漏掉一次填缓存（比如一个由记录回答的块调了 `GetInverseWorldMatrix`），这个实体以后每次真调用都差。缓存填充有钩子，检查 (b) 和清单完整性检查应该抓到。
- **手抄的内联浮点式子**（逆矩阵平移补丁）中间精度错一处就不逐位。W11 是唯一的检查。
- **构建选项和 SIMD 分支漂移。** 导出构建和 reCK2 编 VxMath 的方式不同（`VX_SIMD_*`、分派表），实体会因为和状态库无关的原因出差。接缝的编译期常量管 SSE 分支；分派表 W7 定。导出构建本身用的 VxMath SIMD 设置没有查：实验树的 VxMath CMake 有 `VXMATH_SIMD_LEVEL`（默认 AUTO）和 `VXMATH_SIMD_PROVIDER` 两个选项，导出构建取什么值、有没有定义 `VX_SIMD_NONE`，W4 开头照导出构建的配置核对（第 1 条和这个常量都靠它）。
- **非 x86 平台和 x87 构建走标量分支。** reCK2 没有定义 SIMDe，所以在 ARM64 等非 x86 目标上头文件内联走标量分支；任何 x87（`/arch:IA32`）构建必须定义 `VX_SIMD_NONE`（`VxSIMD.h` 在 x86 没有 SSE2 时报错），也走标量分支。标量的 `Vx3DInverseMatrix` 和 SSE 的不逐位相同，这些平台上的世界块结果不能拿 SSE 导出构建的轨迹对；接缝的编译期常量让这种构建在门里挡下世界块，而不是悄悄出差。
- **C 运行库。** `powf`、`cosf`、`sinf` 的结果取决于运行库；逐位只对导出构建的运行库成立。
- **导出器扰动引擎。** 检查 (a) 守着，前提是导出本身逐次确定，这还没查。
- **钩子清单不全。** 清单按名字列出、grep 查直接写；经别名的写和没被跟踪对象碰到的 setter 仍可能漏。
- **对象行太多。** 对象行要覆盖所有者、消息两端、单元格值、组成员、TT Extra 子树；体积没估。
- **记录体积。** 物理每步移动跟踪集里的很多实体；体积没估。
- **覆盖的洞。** Key Event 的键从不变、Box Box 几乎总是假、Nearest 从不变、TT Extra 只在部分轨迹里跑逐帧路径。故障注入和本机计数陪着，没覆盖的照实留在“没验证的”里。
- **回调门可能挡下全部 TT Extra 调用**（球框脚本里有别的带回调的块，推断，没查）。W15 开头数，挡光了就回来问。
- **插件源码可能链不上**（TT 时间管理器、碰撞），退路是照源码写的 reCK2 类，那就是手抄。
- **争用。** 乙道等导出器那条链，丙道等编译线在重放上的步骤；W0 碰重放的类型检查；W14 碰 `interpreter.*`。甲道的 W3 到 W7 不受阻。
- **堆状态在状态库之外**（TT Extra 和 19 个堆原型），快照不覆盖；原样的块带全局量，多 VM 同进程仍不安全。

## 主会话的裁定（2026-12-21，计划落地时）

- 用户说的“先不跑”指的是那次按“脚本 × 块”的精确计时，不是重新导出轨迹。导出器可以扩展、两关可以重新导出，用户 2026-12-19 已经同意（“能不能改那段记录代码并重新跑这两关”，肯定是要的）。所以第 3 条不再等：乙道和丙道照计划做。
- 第 2 条（范围 W0–W15）、第 4 条（先不做金标准工具）、第 5 条（实验树里只在导出构建、开关后面加钩子）、第 6 条（变换代码照事实自己写）、第 7 条（渲染引擎改成读状态库放到 N6）、第 8 条（输入管理器的源码按固定提交加进来，和另外四份外部输入一样）：照建议定。
- 第 1 条（先对哪种算术）：N2 先在现有的可移植算术轨迹上把状态的搬运和接口做对，这部分和算术无关；用户定了 x87 优先，x87 的对照轨迹另一路正在导出，“原版算术版 VxMath”在 x87 那一支上做，做好之后 N2 的实体变换换成调它，再在 x87 轨迹上对。用户可以改。
- W1（规格和 API 表）不由主会话手写，交给实现链的第一步做，照常审计。
- 这一轮在单独的工作树 `reCK2-n2`（分支 `n2-world`）上跑，和编译线的链并行；每批落地后由主会话合并进 main。甲道的 W3–W7 先做；W0 要等编译线改完 `replay.cpp`。

## 要用户定的

每一条从头说起，写明：取决于它的是什么；没有回答时怎么办。

1. **N2 先对哪一种算术。** 您定过“x87 优先”。今天所有轨迹都来自一个 64 位、用 SSE 算术的构建；还没有 x87 构建导出的轨迹，也还没有 x87 的 VxMath；x87 运算库里正弦、余弦和 `pow` 还没做（它自己的规格里留到以后），而 TT Extra 和 Proximity 要用。所以 N2 现在能拿来逐位对的只有那个 SSE 构建。建议：N2 先对导出构建；状态库这边的矩阵、包围盒、相交运算全部经一个单元（“世界算术接缝”）。要说清的一点：VxMath 的矩阵和向量函数大多是头文件内联，编进每个块和插件自己的单元，所以以后换成 x87 时，要换的是所有外来源码用的 VxMath 头文件和源文件，加上 C 运行库的 `powf`、`cosf`、`sinf`，不只是这个单元；接缝只保证状态库这边不用再改。用 x87 构建导出的轨迹再对。这和编译线的做法一样（第三轮计划 n3-compile.md “这一轮之后”里的“x87 的构建变体和它的对照”）。另一种做法：等 x87 的 VxMath，实体那几步先不对数据。
   - 取决于它：W4、W7、W11、W13 拿什么当对照。没有回答时：照建议做。
   - **已定（2026-12-22）：** 用户先同意过先对可移植轨迹；这次的“可以，而且从x87版导出”取代了它。W11 起用 x87 构建对 x87 版的轨迹。
2. **N2 的范围。** 设计的 N2 那句话写的是数组、消息、激活账本和对象编号、实体变换；它没写组、按键、TT 时间、包围盒、插件参数类型，而最贵的那些块要它们。反过来，前几个块在轨迹走到的路径上不要“对象编号按 CK 的顺序回收”（删了对象以后编号按 CK2 内部一张哈希表的全部历史决定的次序再用；只有 reCK2 自己建删对象时才要紧，前几个块都不建删），也不要计算的消息投递（今天由记录喂，已经对）。建议：N2 是这份计划的 W0 到 W15；计算的消息投递、编号回收、账本世界一半的其余部分、属性、每个 VM 的随机数放进 N2 的第二部分，有块或者不靠轨迹的运行要它们时再计划。这也回答了第三轮计划（n3-compile.md）“要用户定的”第 3 条里“回放的块体不算”时要提前的那一片：数组和 TT 时间管理器就是这里的 W5、W6、W10、W12，按这份计划做，不会重做。
   - 取决于它：哪些步骤在这一轮；设计 §11 的 N2 那句话要不要改。没有回答时：照建议做，在回答之前不改设计文档。
3. **新的导出。** 乙道每一步、丙道全部都要重新导出轨迹，也就是在实验树里跑无渲染的游戏。2026-12-19 您允许过重新导出轨迹（HANDOFF 里记的回答）；之后您最近说了“先不跑”，那句话说的是普查，但重新导出也是运行，两条放在一起不能确定，所以这里再问，不自己定。另外，已有场景从来不按键、不走参考系和重心路径、多数关卡里 TT Extra 不动；要真数据检查这些，得再录一段有按键的人玩的运行。建议：您允许运行时重新导出已有场景；有按键的那段录制以后再说，也要您允许。
   - 取决于它：W8 到 W13、W15。没有回答时：甲道（W0、W1 到 W7、W14）照做，它们只用已有的轨迹和手写测试；乙道、丙道等。
   - **已定（2026-12-22）：** 可以，从 x87 版导出，见“从哪里导出”。有按键的数据由 TAS 场景带来，不另录。
4. **要不要“金标准工具”。** 一个放在实验树里的小工具，链 Ballanced 的 CK2 和渲染引擎（无渲染），对几个手搭的实体、组、数组跑写好的调用序列，把每次调用后的矩阵、标志、包围盒、返回值写成一个文件；reCK2 的测试照同样的序列跑，逐字节比。它能对轨迹走不到的路径（奇异矩阵、`KeepChildren`、`DONTUPDATEFROMPARENT`）说“和 Ballanced 一样”，而不只是“和源码一样”。代价：实验树里多一个工具、要一个 Ballanced 构建、要运行；期望文件里没有轨迹数据，可以进仓库。建议：先不做；哪一步的手写测试和导出数据对不上、又说不清时再做。
   - 取决于它：完成线第 3 层能不能说“和 Ballanced 一样”。没有回答时：不做。
5. **实验树里新的导出补丁。** 世界记录要在实验树里加两类钩子，都只在导出构建、开关后面，游戏构建不变：(a) 渲染引擎里一个只读的诊断访问函数（只读盒和网格边界）和实体的写钩子（按名字列出的那些）（W9）；(b) CK2 里 `CKGroup`、`CKDataArray` 的写钩子（W10）。今天的导出补丁只碰 CK2 和宿主文件，H9 时您同意的是那些改动；渲染引擎完全是新的范围，(b) 和 H9 同一类、同一棵树，但也是新的改动，所以一起问。草稿一里的渲染管理器帧点和宿主按键钩子已经不要了。建议：两类都同意。
   - 取决于它：W9、W10，以及之后的 W11 到 W13、W15。没有回答时：W9、W10 不开始（它们本来也要等第 3 条）；W8 只动导出器自己的文件，照第 3 条的回答做。
   - **已定（2026-12-22）：** 两类都可以，见“从哪里导出”。
6. **变换代码怎样从渲染引擎取。** 传播规则（三个 `*Changed`、补丁、`UpdateBox`）写在 Ballanced 的渲染引擎里，许可证是 Apache-2.0；reCK2 是 BSD-3-Clause。一种做法：照那份源码移植，在这些文件里保留 Apache-2.0 的声明并注明出处的提交。另一种：只照事实（这份计划和规格写下的规则）自己写；逐位需要的那一处浮点式子的运算次序本身是事实，照样保留。建议：照事实写；如果审核发现某处只有照抄才能对上，再问一次。
   - 取决于它：W4、W7 的写法和仓库里有没有 Apache-2.0 的文件。没有回答时：照事实写。
   - **已定（2026-12-22）：** doyaGu 仓库里能直接用的就直接用，不重写（`conventions.md`）。W4、W7 已经按事实写完、逐行核对过，读写的是状态库的记录而不是实体对象，不返工；以后的步骤先查上游有没有。
7. **渲染引擎什么时候改成读状态库。** 设计的 N2 写着“实体变换要改到渲染引擎里的 RCK3dEntity”。这一轮 reCK2 只在重放里跑，重放里没有渲染引擎，改了也没有人用；要等 reCK2 在游戏里跑（N6）。建议：这一轮把约定写进规格（谁拥有矩阵、三个通知、“动过的实体”表的逐项规则、物理的读写点），改渲染引擎在 N6 做，和宿主接入一起。
   - 取决于它：设计 §11 的 N2 那句话；N6 的范围。没有回答时：照建议做，在回答之前不改设计文档。
8. **Key Event 的参数类型从哪里来。** Key Event 的输入参数是 Keyboard Key 类型；重放今天对没登记类型的调用一律不真跑。这个类型不是 CK2 自己的，是输入管理器登记的；那段登记代码在实验树里 Ballanced 的 SDL 输入管理器里，不在 reCK2 现在固定提交的四份输入（CK2、VxMath、积木块、参数运算）里。按第二轮定下的规则，一行类型登记只能照源码写。建议：把输入管理器的参数登记源码按固定提交加进输入（只读、只用来写这一行类型和它的字符串函数）。另一种：Key Event 这一轮不真跑。
   - 取决于它：Key Event 能不能在 W12 真跑（它在排行第八，轨迹里键从不变，真跑主要省时间，不增加检查）。没有回答时：Key Event 留在记录上，W12 其余照做。

以后才要问、现在不用答的：计算的消息投递和编号回收什么时候做（第 2 条的第二部分）；碰撞管理器其余部分和层级盒；重心路径；从关卡文件建初始世界；快照的速度和写时复制。

## 主会话定的

- 世界区放在 `state::Store` 里面（见“为什么这样选”第 1 条）；行为管理器状态到 W14 再搬。
- 记录的容器和索引的具体形式；世界把手放在 `Context` 里的哪张表；`world_math.cpp` 的名字和它的函数清单。
- 世界记录的行种名字和字段次序（W1、W8）；可达表放在导出器里还是一个数据文件里。
- 插件类型的下标和 CK 的不同时怎样报告（W0）。
- TT Extra 回调白名单要不要多收原型（W15 开头的数据）。
- 批次和谁来审；乙道每一步和导出器那条链的先后（总是在它当前一步之后）。
- 丙道每一步、W0、W14 和编译线的先后（落在编译线当时那一步之后，变基）。
- W9 和 W10 合不合成一轮；W5 和 W6 合不合成一轮。

## 审核意见的去向

两份审核（“语义”S1 到 S13，“可行性”F1 到 F12），每条核对过才采纳；改动在正文里。

| 意见 | 去向 |
|---|---|
| S1 把手可能在知道类之前建好 | 采纳：对象行在第一次用到之前写，把手按类建，“不知道”致命；没有世界记录的轨迹照 H9（采纳 F3 的那一半） |
| S2 “没跟踪”和“不存在”混为一谈 | 采纳：三种状态；取决于数据的可达进可达表和门；“不知道”在门里挡，调用中的 `GetObject` 致命只是后备 |
| S3 网格边界是调用中的懒填 | 采纳较便宜的做法（F4 的第一种）：网格行只喂，门要求网格位置位且没有蒙皮；不挂网格钩子；`SetCurrentMesh` 进钩子 |
| S4 TT Extra 的同步回调 | 采纳，和 F2 合并：W14 实现回调，W15 用白名单门；深度标记不做（理由见第 14 条） |
| S5 子次序的证伪不会失败 | 采纳：换成 `DONTUPDATEFROMPARENT` 和递归深度两个改值的证伪 |
| S6 `HASMOVED` / `RESERVED2` 复现不了 | 采纳问题，改用更省的做法：这一轮不建模、屏蔽比较（没有列出的块读它们）；逐项规则写进 N6 约定；帧点去掉 |
| S7 钩子清单漏了写者 | 采纳：按名字列出；载入、删除检查算新映像；grep 直接写检查清单完整 |
| S8 Set Dynamic Position 的门挡不住参考系分支 | 采纳：门只放参考系为空 |
| S9 ARM64 风险写错 | 采纳：改写风险；接缝导出“走 SSE 分支”的编译期常量，不是的构建在门里挡下世界块（CI 只有 x86-64，已读 `ci.yml`）。拒绝“用 SSE 分支的期望位写一个手写测试”：不运行时那些位只能来自轨迹，W11 已经查 |
| S10 接缝不是唯一的 VxMath 算术 | 采纳：重写接缝的定义和第 1 条 |
| S11 x64 整数单元格的高半字两种写法 | 采纳：存完整字，两种写法都写进规格，加一个测试 |
| S12 `GetScript` 读对象自己的脚本数组 | 采纳：脚本数组进对象行，TT Extra 可达范围内都写 |
| S13 点包围盒不是算术；`RegisterNewManager` | 采纳 |
| F1 插件参数类型先挡下 Proximity 和 Key Event | 采纳：新步骤 W0，W2 依赖它；Keyboard Key 成为用户定的第 8 条 |
| F2 回调在 reCK2 里静默返回 | 采纳，和 S4 合并 |
| F3 内联成员读把手字段；把手的类 | 采纳：字段规则保留 `m_ID`、`m_Name`、显示位；`TypeToClassID`、`GetParameterClassID` 进 W3、W5 |
| F4 网格懒填、蒙皮 | 采纳（见 S3） |
| F5 TT 时间管理器的主人；可以直接回答的未决项 | 采纳：状态库是主人，前写后读；`TimeManager.cpp` 原样编；去掉 `GetKeyboardState`、钉住的按键数组、松开回空闲；`FrameTime` 需求位 |
| F6 过度设计 | 大部分采纳：砍第三个分支、`InverseTransform`、`SetWorldMatrix` / `SetLocalMatrix`、重心路径；闭包只到直接父；(b) 本机用完就丢、W11 起由重放模式取代；(e) 缩成表驱动的几组 |
| F7 `VxIntersect_BoxBox.cpp` 链不上；分派表 | 采纳：五个文件或四个桩；分派表在 W7 定；`DllMain` 调 `InitVxMath` 这一点另行核对过 |
| F8 过时的提交号；调试计划的数组写 | 采纳：提交号更新到当前；钩子列 `SetElementValue`；调试计划作覆盖来源 |
| F9 能直接回答的“步骤开头读” | 采纳：换成事实（未知 GUID 返回空、4 字节写零扩展、重放不认得的需求位不挡、无渲染引擎有渲染管理器、物理经 `SetWorldMatrix`、纯虚函数数目） |
| F10 接缝的理由；手抄式子只有一处 | 采纳（同 S10、S13） |
| F11 W5 → W14 的边多余；访问函数可以更小 | 采纳 |
| F12 `Store` 的 `= default` 拷贝和相等 | 采纳：字符串由世界区拥有，自定义拷贝和 `==` |
