# 原型：把 Gameplay_Energy 编译成原生代码（2026-12-18）

用户要求（选项 A）："先编译 Gameplay_Energy 试试"。目的：测出编译能拿回多少，判断编译路线值不值得做。

## 做了什么

工作树 `D:/repos/BallanceMMO-strip`（S1 + 粒子轻量更新之上，未提交），CK2 新增：
- `src/CKBehaviorPlan.h`：S1 的 BehaviorLinkPlan 挪到这里；`BehaviorNative`（图的编译帧：`Run` 整个代替 Execute 的图分支，守卫不满足就返回 FALSE 让解释器跑）。
- `src/CKBehaviorNative.cpp`：Gameplay_Energy 的编译帧（根图 + Timer 子图），按 GUID 和连线结构绑定。
- `CKBehavior`：`NativeRun`（图分支挂钩）、`NativeDrop`（PlanInvalidate 时一起丢）、守卫 `NativeQuiet` / `NativeSubsAre`、`NativePreamble`（无源可发的 PlanFire）、`NativeQueueDelayed`、`NativeFireToIdle`、`NativeDeopt`（中途交还解释器：重建栈和 RESERVED0，跑真 FindNext + `RunIteratorStack` + CheckBehaviorActivity）、第二层的 `NativeEnterSub/LeaveSub/CallFunction/EndOne`。`Execute` 的循环提成 `RunIteratorStack`。
- `CKContext`：`m_NativeMode`（env `BMMO_CK_NATIVE`，默认 0 = 关）和计数；headless 结束时打印 `ck native:`。
- 两层：mode 1 = 调度原生、积木块函数照旧；mode 2 = 另把 Get Cell、Switch On Message、Op（浮点减法）、Test 内联，图结尾内联；2D Text 和 TT_Timer 仍调原函数（它们的类在插件里）。
- 状态一律留在 CK 自己的对象里（标志、IO、连线、参数），所以回退和 BMMO 的脚本捕获都不受影响。

稳态帧（普查得到）：根图每帧只跑 Get Cell（每帧读积分，Found -> 自己，延迟 1）、2D Text、TT_Timer、Switch On Message、Timer 子图；Timer 子图跑 Op（dt = 计时 - 上次）-> Test -> False 回 Op（延迟 1）。Test 为真（该扣分）约 3% 的帧走回退。

仅诊断（落地前必须删）：`BMMO_DIAG_TIME_ROOT`（根脚本计时）、`BMMO_DIAG_STATE_HASH`（每次执行后整张图状态 + Energy/LifeBalls 数组的哈希）、`BMMO_DIAG_STATE_DUMP_AT/FILE`、`BMMO_DIAG_NATIVE_STEPS`（分步周期）。脚本：`D:/repos/ck-engine-perf/apply_native_n1.py`、`apply_native_timer_diag.py`、`apply_native_hash_diag.py`、`apply_native_hash_dump.py`，原生文件 `native/CKBehaviorNative.cpp`（带分步计时）/ `native/CKBehaviorNative.n2.cpp`（不带）。二进制 `native_n2`（第二层 + 哈希诊断）、`native_n2s`（+ 分步计时）。

## 正确性

- 四份公测服务端 journal（L6/L7/L8/L13），mode 0 对 mode 2：每次执行后的状态哈希文件完全相同；物理 journal 逐 tick 0 处不同。L6 上 mode 0/1/2 三者哈希相同。
- 命中：每次根执行约 2 个编译帧（根 + Timer），回退 3%（Test 为真），守卫失败 78–117 次（关卡开始等）。
- 哈希诊断起初每次运行都不同：Object Copy 的 "Dependency Options" 参数存的是指针，已排除 *DEPENDENCIES 类型。
- 没跑 s24、x86、Linux（原生默认关）。

## 速度（干净计时：native_n2，无哈希、无 journal，绑 P 核 15，三种模式交错，3 轮取最小；TSC 约 3.42 GHz）

| 场景 | mode 0 解释器 | mode 1 调度原生 | mode 2 +内联 |
|---|---|---|---|
| L6 回放 | 4706（1.38 µs） | 4737 | 4115（1.20 µs，-13%） |
| L13 回放 | 3798（1.11 µs） | 3965 | 3649（1.07 µs，-4%） |
| 安静关卡 1 | 1764（0.52 µs） | 1777 | 1453（0.43 µs，-18%） |

单轮噪声很大（L13 mode 0 三轮 3798–5219），早先带哈希的单轮数字作废。ballance-tas 同脚本 60.6 ns（约 207 TSC）。

分步（native_n2g，绑核，mode 2；只看比例）：L6 根守卫 781、Get Cell 813、2D Text 980、TT_Timer 481、Switch 168、Timer 子图 1633。守卫紧接着再跑一遍：服务端 451–498（首遍 577–781），安静运行 177（首遍 193）。

## 结论（修正）

- 这个原型（状态留在 CK 对象里）拿回 4–18%；第一层（只把调度原生化）不省。说的是"这个设计拿回的"，不是上限：其中根和 Timer 的守卫就占约 1000/4100，是原型守卫的设计（扫全部子块 + 每个输入 GetRealSource）。
- 内存访问是大头但不是全部：同样的工作，服务端比安静运行慢 2.5–3 倍；守卫在服务端连跑第二遍仍要约 470（安静 177），像是 TLB / 缓存压力（推断，未用硬件计数器证实）。
- 即使在安静运行里（缓存热），解释器 0.52 µs、原型 0.43 µs，仍是 ballance-tas 的 7–8 倍：CK 的参数和 IO 接口本身（虚调用、源查找、传播列表、计划待处理列表）就贵。所以"第三层：紧凑状态 + 写回"能省多少没有测过，只是方向。
- S4 那一侧：稳态里 2D Text + 根 Get Cell（只为显示积分）约 1800/4100，服务端不需要。

## 树的状态

工作树现在 = S1 + 字段布局修正 + 粒子轻量更新 + 本原型 + 仅诊断代码（全部 env 开关，默认关）；不再等于 `patch/ck2_plan_s1.diff`。完整差异存于 `D:/repos/ck-engine-perf/patch/ck2_native_energy_proto_diag.diff`（含新文件）和 `patch/bmmo_native_energy_proto_diag.diff`（含粒子、S1 headless 开关、原生开关、诊断打印）。

## 未做 / 已知

- 没跑 s24、x86、Linux（原生默认关）。
- 哈希文件 36100 行对 36123 次调用：退出时尾部约 23 次没写出，没比较到。
- 内联 Op 没有设置参数运算模块的全局 `_p` 暂存指针（原 ReadFloat 会设），哈希看不到这一点。
- 原型对"运行中改参数连线 / 删参数"只做了源指针比较，没处理参数对象被删的情况。
