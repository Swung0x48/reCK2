# 新播放器：补丁和门槛

新播放器是 BallanceTASStudio 的无头播放器（`BallanceMMOSimTool`），脚本一侧的类换成 reCK2 自己的。它由 [`sdk/engine.py`](../../sdk/engine.py) 构建：同一个固定的 BallanceTASStudio 提交，打上 [`order.txt`](../../sdk/patches/order.txt) 里的补丁，再打 [`hosts/own`](../../hosts/own) 的播放器补丁。库是同一个工作树里的，没有另外固定的提交。今天的播放器（`hosts/ck2`、`hosts/tas-studio`）冻结，只作对照。

```sh
python sdk/engine.py --studio STUDIO --out OUT --target BallanceMMOSimTool
```

现在：能编、能链接，还不能跑一帧，因为帧循环没有建（[`no_frame.cpp`](../../src/classes/no_frame.cpp)）。链接缺名字时，名字和谁要用它写在 `OUT/missing.tsv`。

## 播放器的补丁逐条去了哪里

播放器自己的代码里，除了快照那两个文件，没有一处伸进脚本的类。事件的读取和当前球的读取本来就走公开的成员。

| 旧的（`hosts/tas-studio`） | 做什么 | 现在 |
|---|---|---|
| `0001` | 脚本计时 | 留下，`CKScriptProfile` 在 `sdk/patches/0101`；多一种 `runs`，见下 |
| `0002`、`0007`、`0010`、`0013` | 没人看时换进去的空块 | 留下，合成最后的样子；快照记下构建名的那一处去掉 |
| `0003` | `--activity-log` | 留下，只用 `CKBehaviorManager` 的公开成员；快照的对象名去掉 |
| `0004` | 快照写脚本时告诉监听者 | 去掉：没有快照文件，也没有监听者 |
| `0005` | 凸包目录 | 留下，不碰脚本 |
| `0008` | 数通知 | 去掉：没有通知 |
| `0009` | `--script-image` | 去掉：落地 2 的快照直接拷脚本自己的内存 |
| `0011` 构建 | 按固定提交取 reCK2 | 换成 `engine.py` 和 `sdk/engine.cmake`；`/INCREMENTAL:NO` 留下 |
| `0011` 播放器 | 核函数的链接、`--kernels`、`--kernels-check` | 换成对 reCK2 的调用；要等布局给出链接，现在没有这几个选项 |
| `0012` | `--lean`、驱动、监听者、`--lean-check` | 去掉：只有一种执行方式 |

**快照。** `sdk/patches/0122` 不编译 `studio_snapshot.*` 和 `studio_ck_state.*`，并定义 `BTS_NO_SNAPSHOTS`。批处理里凡是要快照的选项（`--ss-` 开头的），播放器说一句 `--snapshots: this build keeps no snapshots`，以状态 2 结束。和界面连着时，开头的消息说明没有快照，快照设置不理会并说一声，恢复的请求被拒绝。落地 2 把那个文件拆开：世界的一半照旧，脚本的一半换成块的拷贝；那时去掉 `0122`。

## 每个行为跑了几次

`--script-profile runs` 写 `OUT/runs.tsv`：每行一个行为，编号、次数、名字。从载入开始数，菜单也在内。编号加名字是键，因为编号在离开一关以后会再用。

**跑一次**是：一个积木块的函数被调用一次，或者一张图从输入到输出走一遍，不管是谁让它跑的。

不开时不花时间：数的那一条路在交出 `CKScriptProfile` 时选定，不是每帧、每次执行去问。新的帧循环要照办：`PerBehavior` 为真时，每跑一次调用一次 `CKScriptProfile::Ran`。为了省时间特意不去看的睡着的脚本要另外数，不能混在里面。

对照的次数来自今天的播放器，多打 [`hosts/own/census`](../../hosts/own/census) 的两份补丁，只为数数构建，不进 `hosts/ck2`。数的时候总带 `--no-kernels`：精简码直接调用核函数的那条路不经过计数的地方。对照用 CK2 自己的图解释器数，再用精简码数一遍，两遍必须相同。

[`runs_diff.py`](../../hosts/own/runs_diff.py) 比较两份 `runs.tsv`，列出次数不同的行为。

**为什么要有。** 一条弧接错了孩子，输出可以一个字节都不变：两个孩子恰好都不影响物理和事件。只有次数看得出来。

## 门槛（落地 1）

| 一项 | 比什么 | 范围 |
|---|---|---|
| 五档，不带核函数 | 输出逐字节；`none` 按结果 | 37 份，Windows 和 Linux |
| 五档，带核函数 | 同上，并且有积木块接上 | 37 份，Windows 和 Linux |
| `check+k` | 接上的链接和重新做的相同 | 37 份；接上的个数和调用的次数要重新记 |
| `runs` | 输出、每个行为的次数、谁在跑（`activity_diff.py`） | SR01、HS01、HS12，五档；再加三份菜单输入（重开、退出、掉落） |
| `ck_graphs` 的 `own` | 小图和原版的行为相同 | 全部小图，加几个新的 |
| 对象编号 | `runs` 里的编号已经比了活着并跑过的行为；其余的在一份完整的清单里比 | 三份 |
| API 的回答 | 图、端口、参数读出来的和对照相同 | 三份 |

前四项现在就有，写在门槛的工具里；后三项和落地 1 一起来。带核函数的几行等播放器有了 `--kernels` 自动打开。

**不再要的：** `--lean` 的几行和 `--lean-check`、`ck_graphs` 的精简码几种走法、`--script-image check`。它们检查的是旧的做法。完整状态的比较（`state_diff.py`）要快照，落地 2 才回来，在那以前由每档的次数代替。

**对照什么时候重跑：** 只有它的文件变了才重跑（`hosts/ck2`、`tas-studio`、`lean`、`unwatched`、`image` 和 `image` 带的两个源文件；文档不算）。新播放器的门槛先看这一点。
