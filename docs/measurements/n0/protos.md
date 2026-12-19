5 个场景合计：原型 152 种，调用 71857952 次，22096.0 ms。

覆盖调用次数的 90% 要 18 种，99% 要 33 种；覆盖耗时的 90% 要 17 种，99% 要 38 种。

在局部参数里放指针或原始缓冲区（堆上另有状态）的原型：19 种，占调用 19%、耗时 58%。源码里找不到同名原型的：0 种。

| 原型 | 调用次数 | 占调用 | 占耗时 | 每次 ns | 累计耗时 | 堆上状态 |
|---|---:|---:|---:|---:|---:|:---:|
| Particle Systems | 6382680 | 8.9% | 30.1% | 1042 | 30% | 有 |
| TT Scaleable Proximity | 35427252 | 49.3% | 17.8% | 111 | 48% |  |
| Particle Systems | 1676164 | 2.3% | 12.6% | 1658 | 60% | 有 |
| Particle Systems | 954249 | 1.3% | 6.1% | 1413 | 67% | 有 |
| TT Extra | 1066161 | 1.5% | 5.1% | 1060 | 72% | 有 |
| Object Load | 138 | 0.0% | 2.0% | 3195051 | 74% |  |
| Wave Player | 3182027 | 4.4% | 2.0% | 137 | 76% |  |
| TT Set Dynamic Position | 668230 | 0.9% | 1.8% | 602 | 77% |  |
| Test | 1652344 | 2.3% | 1.8% | 243 | 79% |  |
| TT Sky | 335785 | 0.5% | 1.7% | 1096 | 81% | 有 |
| Get Nearest In Group | 334120 | 0.5% | 1.6% | 1038 | 83% |  |
| Get Cell | 1013168 | 1.4% | 1.4% | 316 | 84% |  |
| Physicalize | 46497 | 0.1% | 1.4% | 6629 | 85% |  |
| Box Box Intersection | 406090 | 0.6% | 1.4% | 754 | 87% |  |
| Rotate | 839067 | 1.2% | 1.4% | 361 | 88% |  |
| Op | 997091 | 1.4% | 1.1% | 239 | 89% |  |
| Key Event | 2339851 | 3.3% | 0.9% | 87 | 90% |  |
| Switch On Message | 2345146 | 3.3% | 0.8% | 73 | 91% |  |
| Volume Control | 1006506 | 1.4% | 0.7% | 155 | 92% |  |
| Group Iterator | 721739 | 1.0% | 0.7% | 212 | 92% |  |
| Calculator | 334165 | 0.5% | 0.6% | 398 | 93% | 有 |
| Binary Switch | 1498483 | 2.1% | 0.5% | 78 | 93% |  |
| TT Simple Shadow | 331462 | 0.5% | 0.5% | 348 | 94% | 有 |
| 2D Text | 343453 | 0.5% | 0.5% | 331 | 94% |  |
| Delayer | 1076567 | 1.5% | 0.5% | 104 | 95% |  |
| TT SpeedOMeter | 334160 | 0.5% | 0.5% | 320 | 95% |  |
| Bezier Progression | 361546 | 0.5% | 0.5% | 292 | 96% |  |
| TT ProximityVolumeControl | 259293 | 0.4% | 0.5% | 390 | 96% |  |
| PhysicsCollDetection | 1921174 | 2.7% | 0.4% | 48 | 97% | 有 |
| Pitch Control | 1003404 | 1.4% | 0.4% | 77 | 97% |  |
| Set Diffuse | 401730 | 0.6% | 0.3% | 177 | 97% |  |
| Per Second | 839067 | 1.2% | 0.3% | 81 | 98% |  |
| Sound Load | 17 | 0.0% | 0.3% | 3473291 | 98% | 有 |
| TT_TextureSine | 36748 | 0.1% | 0.3% | 1581 | 98% | 有 |
| TT_Timer | 334125 | 0.5% | 0.2% | 154 | 99% |  |
| Interpolator | 469227 | 0.7% | 0.2% | 98 | 99% |  |

堆上有状态的原型（按耗时）：Particle Systems、Particle Systems、Particle Systems、TT Extra、TT Sky、Calculator、TT Simple Shadow、PhysicsCollDetection、Sound Load、TT_TextureSine、PhysicsContinuousContact、SetPhysicsForce、Texture Load、Particle Systems、Set Physics Hinge、Set Physics Slider、Set Physics Spring、Set Physics Ball Joint、Text Display
