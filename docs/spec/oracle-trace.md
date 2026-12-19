# 对照轨迹的格式（第一轮 S8）

> 这是 Ballanced 里的导出器写出的文件的格式。它给 S9 的重放工具 `tools/oracle-replay` 读：用结构建程序，用镜像建状态，逐次执行重放块调用，再逐项比镜像。
> 导出器的代码在 `tools/oracle/`：`CKDiagOracle.cpp`（导出器本身），`apply_oracle_trace.py`（把它加进一棵 BallanceMMO 实验树，可重复执行），`run_trace.ps1`（跑一次），`check_trace.py`（不用调度器的自检，见 §6）。
> 轨迹文件只在本机（对象名里有玩家编号，公测录像导出的数据也不进仓库）。下面的例子都是手写的。

## 1. 从哪里来

- 导出器是诊断代码，默认关闭；设了环境变量 `BMMO_DIAG_ORACLE=<文件>` 才写。补丁加在实验树的 CK2 里（`submodule/Ballanced/Source/CK2`）和无头引擎里（`BallanceMMOServer/sim/headless_engine.cpp`）。
- **实验树里还有别的实验代码**（加载时链接计划、几档原生执行、别的诊断），导出时都关着：导出器只在 `CKContext` 报告计划模式为 0、原生模式为 0 时才开（对应环境变量 `BMMO_CK_PLAN=0`、`BMMO_CK_NATIVE=0`），否则在标准错误上说明原因、不写文件。所以轨迹来自原样的解释器（`CheckIOsActivation` 走完整的链接扫描，`Execute` 走 `RunIteratorStack`）。文件开头写着当时的开关（§3）。
- 宿主那边的实验代码不归这两个开关管：`BMMO_WORK_CUTS` 没设（文件头写 `-`）是无头引擎的默认值，**默认是开的**。宿主不管这个开关开不开都会换掉 `Random` 一类块的执行函数（它自己的随机数块管理器），开关只决定什么时候换：开着时在加载钩子里换，关着时由无头引擎在开始运行之后、每个锚点处再换。所以结构里有 `fn=host` 的块（§4.3）。这是宿主给块换函数，调度器照常；块调用的效果照样记在记录里。
- 补丁挂了五个钩子，都在 `CKBehavior.cpp`：
  - `CKBehavior::Execute` 的最开头和最后（`return` 之前），只对没有父图的行为（`m_BehParent` 为 0）：开始和结束一条执行记录。最开头在设 `EXECUTEDLASTFRAME` 之前，所以这一位也算在这次执行里，和 reCK2 的 `Interpreter::execute` 一致。
  - `CKBehavior::ExecuteFunction` 里块函数调用的前后（四处调用都在这两个钩子之间，补丁脚本核对了个数）：一次块调用。`ExecuteFunction` 在调用之后按返回值清 `ACTIVE`，这一步是调度器的规则，不算在块调用里；没有函数的块（`m_Function` 为空）不调用，也就没有块调用记录。
  - `CKBehavior::~CKBehavior` 的开头：被跟踪的根脚本销毁时写它的结尾镜像（§5）。
- 同一个 CK context 只有一份导出器状态；同一个进程里第二个 context 写到 `<文件>.1`，依此类推。

## 2. 总体

- 文本文件，ASCII，一行一条，字段用制表符分开。第一个字段是行的种类。`键=值` 形式的字段顺序固定。
- 多字节数一律小端。值写成小写十六进制，空值写 `-`。
- 数字的进制：十六进制、不带前缀的是镜像的值、`oflags=`、`flags=`（`B` 行和 `type` 行）、`ver=`、`cbmask=`、`ret=`、`end` 后的返回值和 GUID；其余都是十进制（`prio`、`cclass`、`delay`、`size`、`class`、`id`、`owner`、`opaque`、根编号、下标、序号、`seq`、`tick`、`max_iteration`）。
- 名字：NULL 写 `-`，否则加双引号，`0x21`–`0x7E` 以外的字节和 `%`、`"` 写成 `%XX`。
- GUID 写成 `d1:d2`，各 8 位十六进制。
- 执行记录先在内存里攒着，这次执行结束时整条写出。所以块里同步执行别的根脚本（“Call Script”）时，被调用者的记录在调用者的记录**之前**；`seq` 是开始的顺序，`in=` 指出它嵌在哪次执行的第几次块调用里。

## 3. 文件头

```
reck2-oracle-trace	1
switch	plan_mode=0	native_mode=0
env	BMMO_CK_PLAN	"0"
env	BMMO_CK_NATIVE	"0"
env	BMMO_CK_NATIVE_OPT	-
env	BMMO_WORK_CUTS	-
env	BMMO_REUSE_KEPT	-
env	BMMO_DIAG_SRAND	"12345"
sort	original	XDeterministicQSort
```

- `switch`：`CKContext` 当时报告的计划模式（`GetBehaviorPlanMode()`）和原生模式（`m_NativeMode`），不是环境变量的字面值。导出器只在两者都是 0 时运行，所以这一行总是两个 0。
- `env`：几个影响执行的环境变量的字面值，没设时为 `-`。只是记下环境，不说明有没有代码读它：比如 `BMMO_DIAG_SRAND` 要有实验树里固定 CRT 随机数种子的诊断补丁才起作用，S8 用的那棵树里没有打这个补丁。
- `sort`：重排同优先级子行为用的排序。导出器只能说出 Ballanced 自己的（`original`，即 `XDeterministicQSort`）；构建选项 `RECK2_SORT` 由重放工具检查（`graph-bytecode.md` §4）。
- `max_iteration <n>`：行为管理器的迭代上限（`CKBehaviorManager::GetBehaviorMaxIteration`，`RunIteratorStack` 的循环上限，默认 8000），重放要用同一个值。游戏文件可以带自己的值（`CKBehaviorManager::LoadData`），Ballance 的就和 8000 不同，所以要从轨迹里读，不能假定。它不在文件头里：第一条执行记录开始时写一次，之后在值变了的那次执行开始时再写。这一行直接写进文件，而记录要到执行结束才写出，所以值中途变了时，在它之前开始、还没结束的外层记录会排在这一行之后（它们开始时用的是旧值）。

## 4. 根脚本、类型、执行记录

### 4.1 `root` 和 `type`

```
root	3	id=1201	name="Gameplay_Ingame"	owner=1188	ownername="All_Gameplay"
type	1cd0e3a0:2f8c6d3d	name="Float"	size=4	flags=0	derived=00000000:00000000	opaque=0
```

- `root <编号>`：一个根脚本第一次执行时写一行。编号从 0 起，按第一次出现的顺序；同一个 `CK_ID` 换成了另一个对象（旧的销毁了），算新的根脚本、新的编号。
- `type <GUID>`：结构里第一次出现一种参数类型时写一行，在用到它的记录之前：类型名、默认大小（`DefaultSize`）、`dwFlags`、`DerivedFrom`、是否“不透明”。没登记的类型（GUID 为 0）没有这一行。
- **不透明的类型**：值是宿主指针或原始缓冲区的类型，按计划只写类型和长度：这种项的值是 8 字节，u32 状态位加 u32 `m_Size`（小端），不是参数的内容。判据是一张表：`CKPGUID_POINTER`、`CKPGUID_VOIDBUF`、`CKPGUID_STATECHUNK`、`CKPGUID_OBJECTARRAY`、`CKPGUID_2DCURVE`、四种 `DEPENDENCIES`，以及派生自它们的类型（`CKParameterManager::IsDerivedFrom`）。不在表里却存着指针的类型，同一场景跑两次比文件就能发现（值会不同），再加进表里。

### 4.2 执行记录

一次 `CKBehavior::Execute(根脚本)` 一条：

```
exec	3	57	seq=4120	tick=88	in=-
x	12	00002000
call	1	4	ret=0
c	4	01000000
c	17	40000000
call	2	30	ret=1
c	33	0000000000002041
p	4	00000000
p	9	40000000
end	0
```

- `exec <根> <第几次> seq=<开始顺序> tick=<主 tick> in=<外层 seq>/<外层第几次块调用>`：第几次从 1 起；`in=-` 表示不嵌在别的记录里（由行为管理器执行）；外层不在块调用里时块调用序号写 `-1`。
- 接着二选一：
  - **结构块和镜像**（这个根脚本第一次执行，或者结构和上次写出的不同，或者上一条记录不能对照，见下）：`struct first` 或 `struct rewrite`，结构的各行（§4.3），`endstruct`，然后 `mirror <项数>`、每项一行 `m <下标> <种类> <值>`、`endmirror`。镜像是这次执行开始时（设 `EXECUTEDLASTFRAME` 之前）的状态，取代之前的一切。
  - **外面改的** `x <下标> <值>`：这次执行开始时和上一条记录结束时相比，值变了的项。
- **块调用** `call <序号> <块> ret=<返回值>`：序号从 1 起；`<块>` 是这个块的行为标志项（种类 0）在镜像里的下标，块不在这个根脚本的走法里时写 `-1` 并加 `id=<CK_ID>`（`graph-bytecode.md` §9“走法之外、调度能碰到的条目”的那种情形）。返回值是块函数返回的 `int`，十六进制。随后 `c <下标> <值>`：这次调用前后（都是现走一遍镜像）值变了的项。块调用里面再调用的块（块直接执行别的行为）算在这次调用里，不单列。块里同步执行别的根脚本时，只记调用者自己的镜像里变了什么，被调用者有它自己的记录。
- **执行后** `p <下标> <值>`：执行结束时和“开始时的状态加上本条记录里各次块调用的改动”相比，值变了的项。也就是调度器自己做的、块调用没说到的那部分。这样把一条记录的所有行（`x`、各个 `c`、`p`）按顺序应用上去，就得到执行结束时的状态。
  - 和计划的字面说法（“执行后和执行前相比”）不同：一项被块调用改了、又被调度器改回原值时，“和执行前比”看不出来，只应用记录就到不了结束的状态，§6 的自检也做不成。执行前后之差仍然能算出来：开始时的状态加上全部 `c` 和 `p`。
- `end <返回值>`：`Execute` 的返回值。

**不能对照的记录。**
- `break <原因>`：结构在这次执行当中变了，镜像的项对不上了。块调用之后发现的，在那次 `call` 行之后写；这条记录到此为止，只剩 `end`。下一条记录一定从完整的结构和镜像开始。下面的 `drop`、销毁、`end -` 三种情况也写 `break`，在发现的地方就地写，可以在一次块调用当中：那次块调用就没有 `call` 行。
- `edited`：项还对得上（同样的条目、同样的位置），但结构的其他内容（优先级、延迟、来源、去向……）在这次执行中变了。记录是完整的，但重放时用的是旧结构，所以这条记录不能当作调度器对错的证据。下一条记录也从完整的结构和镜像开始。
- `drop <根> <原因>`：这个根脚本从此不再跟踪。现在唯一的原因是它在自己的执行里又被执行了一次（块同步执行自己所在的脚本）：外层记录分不清哪些改动是谁的，所以外层记录在那里写 `break`（计入 `break` 数），`drop` 紧跟在外层记录的 `end` 之后，只写一次。之后它不再有记录，也没有结尾镜像。
- 根脚本在自己的执行当中被销毁：记录写 `break`，这条记录在它的 `final` **之后**（§5）；那一行是 `final gone`；如果它之前没有记录，或者之前最后一条记录带 `break`，就是 `final none`（`CKDiagOracleDestroyed`：没有可比的状态时写 `none`；`edited` 的记录仍然留下可比的状态）。
- `end -`：这次 `Execute` 没有走到它的结尾钩子（一个异常从里面穿出去，被外面的 `ExecuteFunction` 接住：它接住块函数里的一切异常，`CKBehavior.cpp` `ExecuteFunction`）。这样的记录前面有 `break`。
- `untraced id=<CK_ID> <原因>`：不在任何记录里的一行。一个根脚本的 `CK_ID` 换成了另一个对象，而旧的那个的记录还开着：新对象的这次执行不跟踪。

### 4.3 结构

结构块里每个条目一行，顺序就是镜像的走法遇到它们的顺序（每个条目只列一次）；行首是种类和条目在本结构里的编号 `#n`（从 0 起）。引用写成 `#n`（本结构里的条目）、`x<CK_ID>`（走法之外的对象，块的末尾有它的 `X` 行）或 `0`（NULL）；列表用逗号分开，空列表写 `-`。标志字只写程序位（状态位在镜像里，`graph-bytecode.md` §2 的拆分）。

```
B	#0	id=1201	name="Gameplay_Ingame"	oflags=00000001	kind=graph	flags=00000002	prio=0	cclass=19	owner=1188	parent=0	target=0	proto=00000000:00000000	ver=0	fn=none	cb=none	cbmask=0	in=#1	out=-	pin=-	pout=-	loc=-	subs=#3,#9	links=#2	ops=-
I	#1	id=1202	name="In"	oflags=10000001	owner=#0	links=#2
L	#2	id=1210	name=-	oflags=00000001	start=#1	end=#4	delay=0
B	#3	id=1203	name="Timer"	oflags=00000001	kind=function	flags=00000108	prio=0	cclass=19	owner=1188	parent=#0	target=0	proto=1a2b3c4d:5e6f7081	ver=10000	fn=proto	cb=none	cbmask=0	in=#4	out=#5	pin=#6	pout=-	loc=#7	subs=-	links=-	ops=-
...
X	x977	class=37	name="Ball Position"
```

| 行 | 字段 |
|---|---|
| `B` 行为 | `kind`（`graph`：有 `m_GraphData`；`function`：有 `m_BlockData`；`none`）、`flags`（`m_Flags` 的程序位）、`prio`、`cclass`（兼容类）、`owner`（所属对象的 `CK_ID`，世界对象，不是引用）、`parent`、`target`（目标参数；`CK_ID` 不为 0 却找不到对象时写 `stale`）、`proto` / `ver`（`m_BlockData` 的 GUID 和版本）、`fn` / `cb`（执行函数、回调：`none` 没有，`proto` 是这个 GUID 的原型给的，`host` 是别的，比如 `SetFunction` 换上的）、`cbmask`、`in` `out` `pin` `pout` `loc`（各列表）、`subs` `links` `ops`（图的三个列表，函数块是 `-`） |
| `I` IO | `oflags`（方向位在这里）、`owner`、`links`（`CKBehaviorIO::m_Links`，从它出发的链接，按 CK 的顺序；可以有不在任何图的链接列表里的链接） |
| `L` 链接 | `start`、`end`、`delay`（初始延迟） |
| `Pi` 输入参数 | `type`、`owner`、`source`（有共享位时是共享的那个输入参数，否则是直接来源） |
| `Po` 输出参数、`Pl` 局部参数 | `type`、`owner`；`Po` 另有 `dests`（去向，按顺序）。按条目的类（`CKCID_PARAMETEROUT`）分，参数运算的输出也是 `Po` |
| `O` 参数运算 | `op`（运算 GUID）、`in1`、`in2`、`out`、`owner` |
| `X` 走法之外的对象 | `class`（CK 的类编号）、`name` |

每行在种类和编号之后都有 `id`（`CK_ID`）、`name`、`oflags`（对象标志的程序位）。

**结构变没变**就是比这段文字：每次执行开始时按当时的对象现写一遍，和上次写出的逐字比；执行结束时再写一遍，和开始时的比（不同就是 `edited`）。块调用前后比的是镜像各项的条目和种类（不同就是 `break`）。

## 5. 结尾

```
tail	3
x	12	00000000
final	3	alive
mirror	240
m	0	0	01000000
...
endmirror
stats	roots=4	execs=100	calls=700	rewrites=1	breaks=0	edited=0	drops=0	gone=1	untraced=0
endtrace
```

- `final <根> <怎么来的>` 加一份完整镜像，每个没有 `drop` 的根脚本一份：
  - `alive`：导出器关闭时（无头引擎析构时）根脚本还在、结构和最后一次写出的相同：前面有一段 `tail <根>`，是最后一次执行之后外面又改了的项（`x` 行），镜像是关闭时现走的。
  - `gone`：根脚本在运行中被销毁（`~CKBehavior`），镜像是它最后一次执行结束时的状态。在它自己的执行当中被销毁时，那条记录带 `break`，在 `final` 之后写出。
  - `last`：还在，但结构变了，或者同一个 `CK_ID` 换了对象；镜像是最后一次执行结束时的状态。
  - `none`：最后一条记录不能对照（`break`），没有可比的状态，不带镜像。
- `stats`：根脚本数、执行记录数、块调用数、结构重写数、`break` 数、`edited` 数、`drop` 数、`final gone` 数、`untraced` 数。每个都等于文件里那种行的个数，根脚本数减 `drop` 数等于 `final` 数。
- 没有 `endtrace` 行说明进程没有正常结束，文件不完整。

## 6. 自检

`tools/oracle/check_trace.py <文件>` 不用调度器检验文件本身（S9 的第一遍）：每个根脚本从结构块的镜像开始，按顺序应用 `x`、`c`、`p`、`tail` 行，遇到 `break` 就作废、等下一个结构块，到 `final` 时必须和那份镜像逐项相同。它还核对：`stats` 的各项和文件里数出来的相同；没有 `drop` 的根脚本各有一个 `final`；`final` 之后的记录带 `break`；`final` 的镜像和推出的状态种类也相同；下标在范围内；`call` 指的是种类 0 的项；`x` 和 `p` 行不会把一项“改”成它已有的值（这两种行是对着记录推出的状态算的；`c` 行是对着现走的镜像算的，里面包含记录没说的调度器改动，不核对这一条）。

这个自检只说明导出和读取前后一致，不说明镜像本身对：镜像的走法和每项的编码照 `graph-bytecode.md` §8.2，由 S9 用 reCK2 的 `state::mirror` 对照。

## 7. 没定的

- ~~走法之外的条目（块调用记成 `-1`，引用记成 `x<CK_ID>`）怎么在 reCK2 里建，由 S9 定~~：S9 定下（§8）。引用 `x<CK_ID>` 的对象按 `X` 行的类建成游离的条目（不在任何列表里，没有状态），类没有对应种类的引用建成 NULL 并计数；带 `call -1` 的记录不重放，单独计数。
- 不透明类型的表是按 CK2 自己登记的类型列的；积木块登记的类型里有没有存指针的，要靠两次运行比文件来发现。S8 在安静的第 1 关上同时启动了两次：除了一个读本机内存状态的块（`TT GetMemoryStatus`）的输出参数，两个文件逐字节相同，没有发现漏掉的指针类型；联机回放里出现的参数类型第 1 关里都有。不同时间启动的两次不一样：菜单脚本里的 `Random` 块给出不同的数，联机回放里之后的执行次数也跟着变。S8 用的那棵树里没有读 `BMMO_DIAG_SRAND` 的代码，CRT 的随机数种子按时间定（同一秒启动的两次碰巧相同），所以轨迹不能逐字节复现，这不是导出器的问题；重放用的是记录里块调用的效果，不受影响。
- `edited` 的记录现在只是标出来；要对照它们，得知道结构是在第几次块调用里变的，导出器没有记。

## 8. 重放（第一轮 S9）

`tools/oracle-replay`（命令 `reck2-oracle-replay <文件>`）读这种文件，在 reCK2 上分三遍对照（`n1-core.md` S9）。它怎么读、哪里是它自己定的：

- **程序原样装进去。** 每个结构块建一个新的模块：条目 `#n` 就是模块里的第 n 号条目（`Module::restore`，和二进制解码一样直接装），所以 `subs=`、各个 `links=`、`dests=` 都是文件里的顺序，不经过编辑操作，不重排。`X` 行的对象排在后面，按类建成游离的条目（类 2 是输入参数，3、45、46 是输出 / 局部参数，4、6、8、9 是运算、链接、行为、IO；别的类建成 NULL），没有状态。原型导入再排在后面；`target=stale` 用一个释放了的编号，把手失效。`fn=proto` 的块按原型 GUID 和版本登记回放核函数，`fn=host` 的按宿主编号登记，`fn=none` 不登记（CK 里没有函数的块）。原型绑定（`binding`）文件里没有，取报出的原型；调度器不读它。
- **状态按镜像装进去**（`state::load_item`，`graph-bytecode.md` §8.2）：先 `add_script`，再逐项写镜像的值，盖掉 `add_script` 给的初值（倒数计数 1、“就是所属对象”的值）。不透明类型的项（§4.1）在状态库里存成长度个 0 字节，比较时换回文件的写法（状态位加长度）。
- **第 0 遍**：走法遇到条目的顺序要和结构块的编号顺序一样（`O` 行不是走法的位置，不算），项数和每项的种类要和镜像一样，装进去再读出来的镜像要和文件逐字节相同。
- **第 1 遍**：只按顺序应用 `x`、`c`、`p`、`tail`，到 `final` 必须等于那份镜像，不经过模块和调度器。
- **第 2 遍**：每条可以对照的记录，先把 `x` 写进状态库（上一条有差异或没重放时，整份重新装入），用 0 档执行一次根脚本（`Interpreter::execute`），每个块的核函数换成回放核函数：它核对这个块就是记录里下一次 `call` 的那个块，把那次调用的 `c` 行写进状态库（原样写入，不经过值模块，不传播：传播的结果本来就在 `c` 行里），返回记录的返回值。执行完核对调用的次数和 `Execute` 的返回值，再把整份镜像和“开始 + `x` + 全部 `c` + `p`”逐项比。
- **第 2 遍看不到的一种错**：`c` 行是整项覆盖。调度器在某次块调用之前写进某一项的内容，如果那次调用的 `c` 行又写了这一项，就被记录里的值盖掉了，调度器在那里的错只有留在别处才看得出来。两份现有的文件里，`c` 行大量写的是 IO 的激活位和参数的值，偶尔写行为标志，从不写链接状态和延迟链接表 / 迭代栈那一项；所以后两样完全是调度器自己算出来再比的。
- **解释器放在状态库之外的“本帧执行过”列表**（`CKBehaviorManager::m_Behaviors`）：每条记录用一个新的解释器，列表从空开始、用完就丢。`begin_frame` 不调用：CK 下一帧开头清掉 `EXECUTEDLASTFRAME`（`PreProcess`）这件事在文件里是下一条记录的 `x` 行，已经由外面给出；再调一次就会在同一帧第二次执行时错清。
- **迭代上限**：一条记录用它开始之前写出的最后一个 `max_iteration`（`set_max_iterations`）。这一行在“看到新值的那条记录”开始时写出，所以对“`seq` 大于这一行之前写出的全部记录”的记录生效；那时还开着、在这一行之后才写出的外层记录会被算成新值，这是唯一读错的情形（两份现有的文件里只有一行）。
- **不能对照的记录**（`break`、`edited`、`end -`、`final` 之后的、带 `call -1` 的、`in=` 不是 `-` 的，以及根脚本没有通过第 0 遍的）不重放，按原因分别计数；完整的记录照样推进第 1 遍的状态，带 `break` 的作废到下一个结构块。`drop`、`untraced` 也计数。
- 只有构建选项 `RECK2_SORT` 是 `original` 的构建能运行（`program::sort_option_name()`），否则拒绝。
- 仓库里的小例子 `tests/data/toy.trace` 是手写的（名字和数字都是编的），`tests/oracle_replay_test.cpp` 和 CTest 的 `reck2_oracle_replay` 用它跑三遍。
