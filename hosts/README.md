# 宿主补丁

把 reCK2 装进现成的 CK2、以及用它的宿主，所需要的改动。计划见 [`docs/impl/script-goal.md`](../docs/impl/script-goal.md)。这里只有补丁和小工具；引擎的源码、游戏文件和参考 TAS 都不在仓库里。

| 目录 | 是什么 | 打在哪 |
|---|---|---|
| `ck2/` | 对 CK2（和少数积木块）的补丁，路径从 BallanceMMO 的根目录算起 | BallanceMMO `275831ae`（Ballanced `899db89`、CK2 `a821135`、CKBuildingBlocks `15ffead`），连同 BallanceTASStudio 自己的补丁 |
| `tas-studio/` | 对无头 TAS 播放器的补丁（`engine/host`） | BallanceTASStudio `12d05b1` |
| `tools/` | 读量出来的结果 | — |

两份同名的补丁要一起用。`ck2/` 单独也能打在上面那个 BallanceMMO 提交上（只查过能打上，没有单独编过），但没有宿主去开它。

## 构建

在 BallanceTASStudio `12d05b1` 的一份自己的检出里（带 `third_party/BallanceMMO` 和它的子模块、`third_party/SDL`）：

```sh
cp RECK2/hosts/ck2/*.diff engine/patches/common/          # 编号从 0101 起，排在它自己的补丁后面
git apply RECK2/hosts/tas-studio/*.diff
python engine/build/build_engine.py --flavour x64soft --out OUT
```

环境变量见那个脚本开头的说明。它把固定的源码导出到 `OUT/src`，依次打补丁，编出 `BallanceMMOSimTool`（64 位，x87 软件模拟，RelWithDebInfo）。

对照：`engine/tools/gate_host.py` 放全部参考 TAS；和没打补丁的引擎比时，`trace.bin`、`events.bin`、`level.bin`、`trace.txt` 逐字节相同，`done.json` 除了三个计时字段相同。

## 补丁

### 0101 script-profile：脚本阶段的计时

- **开关：** 播放器的 `--script-profile total` 或 `--script-profile scripts`，结果写到 `OUT/script_profile.json`。不给就是关。
- **`total`：** 每个 tick 把 CK2 自己一直在量的 `TotalBehaviorExecution` 加起来，不多读一次时钟。总数用这个。
- **`scripts`：** 另外量每个根脚本每次执行，并把其中建凸包、载入文件的时间分出来。每次执行多读两次时钟，所以逐个脚本的数要按比例缩到 `total` 的总数（`tools/script_times.py` 会做）。
- **“建凸包”** 是 `CKIpionManager::BuildCollisionSurface` 整个函数；**“载入文件”** 是 `CKContext::Load`，含解析和建对象，不只是读盘。两者都只算根脚本执行期间的。
- **分两段报：** `hidden_ticks` 是发出载入消息以后、第一帧输入之前的 34 个 tick；`frames` 是有输入的帧，载入关卡在这一段里。
- 计时放在“逐个对象执行”的循环里，不在 `CKBehavior::Execute` 里：根脚本里再执行别的根脚本时，时间算在外层，各项相加不会重复。
- 状态属于宿主给的那个 `CKScriptProfile` 对象，每个 `CKContext` 一个指针，放在原有字段后面（2002 年的 DLL 把前面的偏移编死了）。
- 关着时的代价：每个根脚本执行、每个 tick、每次建凸包、每次载入各多一次空指针判断。

```sh
BallanceMMOSimTool --studio-host --batch --tas RAW --level N --root GAME --out RUNS/x-SR01-total-r1 --script-profile total
python hosts/tools/script_times.py RUNS x SR01 --roots 40
```
