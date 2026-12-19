# Where Ballanced's script phase goes (2026-12-18)

Engine: TAS Studio's pinned BallanceMMO x87 branch 275831ae, x64 x87-soft SimTool (`bal_x64soft`, RelWithDebInfo + pdb),
HS12 x2 + HS01 x2, pinned P-core. Sampler: `sampler64.py` (thread suspended only to copy registers + stack, StackWalk64
on the copy after resume; the game ran at its normal speed, 11.64 s for HS12), `analyze_prof64.py`. 5 549 samples, of
which 1 803 in the script phase (stack holds CKBehaviorManager::Execute).

Script phase by bucket:
- 40.8 %  particle systems (GeneralParticleSystem; half of it the x87-soft model's arithmetic in this x87 build)
- 25.4 %  CK machinery outside BBs (CheckIOsActivation 10.6 % alone: every executing graph scans all of its links;
          CKBehavior::Execute 3.4, FindNextBehaviorsToExecute 2.0, IsActive 1.9, ExecuteFunction 1.7, ...)
- 14.8 %  gameplay BBs (SetDynamicPosition 2.7, Extra 2.0, KeyEvent 1.1, Test 1.1, ScaleableProximity 0.9, Rotate 0.9,
          ArrayGetElement 0.7, GetNearestInGroup 0.6, Op 0.5, BoxBoxIntersection 0.5, ...)
-  7.2 %  UI / menu BBs (PushButton2 5.9 % - 2D picking every frame -, Text2D)
-  5.0 %  always-on timers (VxTimeProfiler -> QueryPerformanceCounter in every CKBehavior::Execute)
-  4.5 %  level load (Physicalize)
-  1.4 %  sound BBs, 0.9 % sky / effects
Parameter access as top frame: 6.5 % of the script phase (GetRealSource 1.6 %).
