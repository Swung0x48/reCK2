# 宿主补丁

把 reCK2 装进现成的 CK2、以及用它的宿主，所需要的改动。计划见 [`docs/impl/script-goal.md`](../docs/impl/script-goal.md)。这里只有补丁和小工具；引擎的源码、游戏文件和参考 TAS 都不在仓库里。

| 目录 | 是什么 | 打在哪 |
|---|---|---|
| `ck2/` | 对 CK2（和少数积木块）的补丁，路径从 BallanceMMO 的根目录算起 | BallanceMMO `275831ae`（Ballanced `899db89`、CK2 `a821135`、CKBuildingBlocks `15ffead`），连同 BallanceTASStudio 自己的补丁 |
| `tas-studio/` | 对无头 TAS 播放器的补丁（`engine/host`） | BallanceTASStudio `12d05b1` |
| `unwatched/` | 换进去的空块（源文件，和引擎一起编译），以及它们允许改动的状态清单 | 拷进 `engine/host/` |
| `tools/` | 读量出来的结果，比较完整状态 | — |

`ck2/0101` 和 `tas-studio/0001`、`ck2/0103` 和 `tas-studio/0002` 各是一对，要一起用。

## 构建

在 BallanceTASStudio `12d05b1` 的一份自己的检出里（带 `third_party/BallanceMMO` 和它的子模块、`third_party/SDL`）：

```sh
cp RECK2/hosts/ck2/*.diff engine/patches/common/          # 编号从 0101 起，排在它自己的补丁后面
git apply RECK2/hosts/tas-studio/*.diff
cp RECK2/hosts/unwatched/*.h RECK2/hosts/unwatched/*.cpp engine/host/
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
python hosts/tools/compare_scripts.py RUNS x --rows 30      # 实际和统一口径两个数，和 ballance-tas 自己的逐脚本输出并排
```

### 0102 clock-only-when-profiling：只在量的时候读时钟

原来每个行为、每个参数运算每执行一次都读两次时钟，没人看也读。改成只有打开 CK2 自己的 profiling（`CKContext::EnableProfiling`）时才读。没有另外的开关：不开 profiling 时这些时间本来就没有人读，结果逐字节不变。

### 0103 unwatched：没人看、没人听

- **开关：** 播放器的 `--unwatched age` 或 `--unwatched none`（只用于 `--batch`）。不给就是关，引擎和没打补丁的逐字节相同。
- **做法：** 脚本一个不少地照跑，只把“只画画、只出声”的积木块换成什么都不做的替身：端口、输出、在哪一帧输出、返回值都照旧。用 CK 自己的 `CKBehavior::SetFunction` 换，不改 CK2；在一个管理器的 `PostLoad` 里做，那时所有积木块的载入回调都跑完了，以后再载入的文件也会经过这里，拷贝出来的积木块带着替身。
- **一张表：** [`unwatched/unwatched_blocks.cpp`](unwatched/unwatched_blocks.cpp) 的 `kTable`，每个积木块一行；玩法也用到的块写明只在哪几个脚本里换。端口行为和 Virtools 自己的 `Nop` 一样的，直接用 `Nop` 注册的函数；其余三个替身：
  - `nop_on_target`：没有目标时照原版什么都不做、输入也留着，有目标时同 `Nop`。
  - `work_when_triggered`：有输入的那一帧交给原来的函数（输出、第一次要建的对象都在那一帧），中间的帧只表示“还在跑”。
  - `no_particles`：粒子块开着就一直开着，一关就结束，没有粒子。
- **粒子两档：**
  - `age`：粒子块照跑，取随机数、出生、寿命、结束的那一帧都和原版一样，只是粒子不动、不变色（`ParticleManager::SetUnseen`）。
  - `none`：一颗粒子也没有，不取随机数。**TAS 宿主用这一档**：三个爆炸脚本的随机数是宿主自己的，球不受影响。加了 `--tas-orig-random` 时它们和粒子共用随机数，播放器拒绝 `none`，用 `age`。
- **宿主自己的块：** `ParticleManager` 认粒子块改看原型的函数，不看当前的函数，快照才认得出换了替身的粒子块。

看过、没有换的：

| 积木块 | 为什么 |
|---|---|
| Wave Player | 平时每帧只问一句放完没有；没有声卡时原版已经不干别的。什么时候结束取决于声音对象 |
| TT Set_2DSprite | Gameplay_Energy 的 Move LifeEnd 会把精灵的位置读回来 |
| Set Position、Rotate（表里没写的脚本） | 移动的是别的对象，没有证明只有画面用 |
| Set 2D Material、Set Fog、Set Alpha Test、Set Material Z Buffer、载入贴图和声音、Position On Curve、Planar Filter、Text Display | 整局只执行几次 |
| Show、Hide | 显不显示会被别的块读 |
| Op、Test、Calculator、Bezier、Interpolator、Per Second、Sequencer、Parameter Selector、Get Cell、PhysicsCollDetection、PhysicsContinuousContact、TT SpeedOMeter、TT_LinearVolume、TT_GetSoundProperties、TT Extra | 算出数来给图用，哪怕最后只有声音用它 |

## 比较完整状态：`tools/state_diff.py`

球轨迹和事件相同还不够：故意让粒子早一帧死，37 份参考的轨迹、事件、哈希仍然全部相同，只有完整状态看得出来。所以另比整个引擎的状态（播放器快照里的全部内容，按对象、按字段拆开）：

```sh
R="--studio-host --batch --tas RAW --level N --root GAME --snapshots 10000 --ss-cold 1"
BallanceMMOSimTool $R --out OUT/a --ss-export A
BallanceMMOSimTool $R --out OUT/b --ss-export B
BallanceMMOSimTool $R --out OUT/c --ss-export C --unwatched age
python hosts/tools/state_diff.py A C --again B --except hosts/unwatched/state_exceptions.txt
```

- 导出的目录要先建好。A、B 是同一个引擎、同样参数的两次运行：它们之间就不同的地方（没写过的内存）不算数。
- 清单以外有任何一处不同就列出来，返回 1。清单每行写明字段、对象、理由；`none` 再加上 `state_exceptions_no_particles.txt`。
- 活动对象表另比两边都有的对象的先后次序，它就是脚本执行的次序。
