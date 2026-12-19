# Headless vs headless, script by script (2026-12-18)

Ballanced x64 SimTool --tas (TAS Studio x87 build 275831ae, CK per-root timers scaled to the unprofiled script total) vs ballance-tas native (runtime-profile), same TAS, P-core. compare_scripts.py TAG MS.

```
SR01: ours profiled 891.3 ms -> scaled to 691 ms (x0.775); theirs scripts 37.8 ms
category    ours ms  frames   n |  tas ms  calls   n  script
加载             92.4      98   1 |   15.52     98   1  Levelinit_build
玩法             86.1   20483   1 |    8.55  20484   1  Gameplay_Ingame
菜单/界面          76.2   20586   1 |    0.00      0   0  Menu_Main
声音/音乐          62.6   20586   1 |    0.00      0   0  Sound_Manager
加载             29.5      18   1 |    2.20     18   1  Loading_Manager
粒子/动画帧         27.2    9409   1 |    0.00      0   0  P_Extra_Life Anim Script
粒子/动画帧         26.9   20071   4 |    0.01     11   4  P_Extra_Point_Frame2 script
粒子/动画帧         25.5   20071   4 |    0.00     11   4  P_Extra_Point_Frame3 script
粒子/动画帧         24.9   20071   4 |    0.00     11   4  P_Extra_Point_Frame6 script
粒子/动画帧         24.4   20071   4 |    0.00     11   4  P_Extra_Point_Frame5 script
粒子/动画帧         24.3   20071   4 |    0.00     11   4  P_Extra_Point_Frame4 script
粒子/动画帧         24.2   20071   4 |    0.00     11   4  P_Extra_Point_Frame1 script
玩法             23.3   60314   4 |    3.21  21852   4  P_Extra_Point_MF Script
玩法             21.3   20474   1 |    1.05  20475   1  Gameplay_Energy
玩法             17.3    6360   1 |    1.13    220   1  PE_Balloon Script
声音/音乐          15.7   20482   1 |    0.00      0   0  Music_Manager
玩法             13.7   20586   1 |    0.12    289   1  Event_handler
玩法             11.5   20474   1 |    1.11  20475   1  Gameplay_Events
天空/阴影/闪电       11.0   19651   1 |    0.00      0   0  Ball_Shadow
天空/阴影/闪电       10.3   20474   1 |    0.00      0   0  Gameplay_Sky
玩法              7.9   33232   2 |    0.17   1105   2  PC_TwoFlames_MF Script
天空/阴影/闪电        6.9   20444   1 |    1.19   1057   1  Ball_LightningSphere
玩法              6.7   20474   1 |    0.41   3509   1  P_Extra_Life_MF Script
菜单/界面           4.7     160   1 |    0.07    161   1  Gameplay_Tutorial
粒子/动画帧          2.0    2176   2 |    0.00      1   1  PS_FourFlames_Flame_B script
粒子/动画帧          1.9    2112   2 |    0.00      4   2  PC_TwoFlames_SmallFlameB script
粒子/动画帧          1.7    2112   2 |    0.00      4   2  PC_TwoFlames_SmallFlameA script
玩法              1.6    2959   2 |    0.22     89   2  P_Modul_01_MF Script
粒子/动画帧          1.6    2176   2 |    0.00      1   1  PS_FourFlames_Flame_D  script
粒子/动画帧          1.5    2176   2 |    0.00      1   1  PS_FourFlames_Flame_C  script
玩法              1.4    7719   1 |    0.06    520   1  PS_FourFlames_MF Script
粒子/动画帧          1.4    2176   2 |    0.00      1   1  PS_FourFlames_Flame_A  script
粒子/动画帧          1.4    1607   2 |    0.00      3   2  PC_TwoFlames_CenterFlame script
玩法              0.5      20   1 |    1.20     20   1  Gameplay_SectorManager
加载              0.0       1   1 |    1.39      1   1  P_Modul_34_Init
-- by category (ms): ours / theirs
  加载            122.1 /   19.17
  玩法            192.0 /   17.35
  声音/音乐          78.3 /    0.00
  菜单/界面          80.9 /    0.07
  天空/阴影/闪电       28.1 /    1.19
  粒子/动画帧        189.6 /    0.03
```
```
HS01: ours profiled 1154.7 ms -> scaled to 931 ms (x0.806); theirs scripts 42.2 ms
category    ours ms  frames   n |  tas ms  calls   n  script
菜单/界面         114.7   24779   1 |    0.00      0   0  Menu_Main
玩法            111.7   24676   1 |    9.80  24677   1  Gameplay_Ingame
声音/音乐          90.6   25371   1 |    0.00      0   0  Sound_Manager
加载             82.0      98   1 |   15.73     98   1  Levelinit_build
粒子/动画帧         50.0   36903   4 |    0.00     12   4  P_Extra_Point_Frame3 script
粒子/动画帧         48.9   37106   4 |    0.01     12   4  P_Extra_Point_Frame2 script
粒子/动画帧         45.7   37355   4 |    0.00     12   4  P_Extra_Point_Frame1 script
粒子/动画帧         45.4   36473   4 |    0.00     12   4  P_Extra_Point_Frame6 script
粒子/动画帧         45.2   36713   4 |    0.00     12   4  P_Extra_Point_Frame4 script
粒子/动画帧         45.0   36596   4 |    0.00     12   4  P_Extra_Point_Frame5 script
玩法             34.2   73478   4 |    5.12  39005   4  P_Extra_Point_MF Script
玩法             29.0   25259   1 |    1.37  25260   1  Gameplay_Energy
声音/音乐          25.6   25267   1 |    0.00      0   0  Music_Manager
加载             19.4      18   1 |    2.40     18   1  Loading_Manager
玩法             18.2    6732   1 |    1.11    228   1  PE_Balloon Script
玩法             17.9   25371   1 |    0.26    887   1  Event_handler
玩法             15.0   24667   1 |    1.36  24668   1  Gameplay_Events
粒子/动画帧         14.8    4854   1 |    0.00      0   0  P_Extra_Life Anim Script
天空/阴影/闪电       13.8   24436   1 |    0.00      0   0  Ball_Shadow
天空/阴影/闪电       13.7   25259   1 |    0.00      0   0  Gameplay_Sky
玩法             11.4   41353   2 |    0.22   1704   2  PC_TwoFlames_MF Script
天空/阴影/闪电        7.2   25229   1 |    1.21   1057   1  Ball_LightningSphere
玩法              4.5   13738   1 |    0.25   1766   1  P_Extra_Life_MF Script
菜单/界面           3.0     592   1 |    0.11    592   1  Menu_Pause
粒子/动画帧          2.2    2176   2 |    0.00      1   1  PS_FourFlames_Flame_B script
粒子/动画帧          2.0    2093   2 |    0.00      4   2  PC_TwoFlames_SmallFlameB script
粒子/动画帧          1.9    2294   2 |    0.00      3   2  PC_TwoFlames_CenterFlame script
玩法              1.9    9168   1 |    0.07    535   1  PS_FourFlames_MF Script
玩法              1.8    3534   2 |    0.24    108   2  P_Modul_01_MF Script
粒子/动画帧          1.7    2093   2 |    0.00      4   2  PC_TwoFlames_SmallFlameA script
粒子/动画帧          1.7    2176   2 |    0.00      1   1  PS_FourFlames_Flame_D  script
粒子/动画帧          1.5    2176   2 |    0.00      1   1  PS_FourFlames_Flame_A  script
粒子/动画帧          1.5    2176   2 |    0.00      1   1  PS_FourFlames_Flame_C  script
菜单/界面           1.5     595   1 |    0.00      0   0  Menu_YesNo
粒子/动画帧          1.1    1188   4 |    0.01     11   4  P_Extra_Point_Frame0 script
玩法              0.5      20   1 |    1.16     20   1  Gameplay_SectorManager
加载              0.0       1   1 |    1.52      1   1  P_Modul_34_Init
-- by category (ms): ours / theirs
  加载            101.6 /   19.73
  玩法            248.5 /   21.07
  声音/音乐         116.2 /    0.00
  菜单/界面         120.0 /    0.17
  天空/阴影/闪电       34.7 /    1.21
  粒子/动画帧        309.9 /    0.04
```
```
HS12: ours profiled 3597.2 ms -> scaled to 2878 ms (x0.800); theirs scripts 132.5 ms
category    ours ms  frames   n |  tas ms  calls   n  script
玩法            342.2   64260   1 |   36.07  64261   1  Gameplay_Ingame
菜单/界面         278.8   64401   1 |    0.00      0   0  Menu_Main
声音/音乐         273.0   65242   1 |    0.00      0   0  Sound_Manager
粒子/动画帧        215.4   74884  11 |    0.00      0   0  P_Modul_18_Particle Script
粒子/动画帧        160.0  123385   6 |    0.01     38   6  P_Extra_Point_Frame2 script
粒子/动画帧        157.7  126735   6 |    0.01     38   6  P_Extra_Point_Frame1 script
粒子/动画帧        150.7  112479   6 |    0.02     38   6  P_Extra_Point_Frame5 script
粒子/动画帧        145.9  112246   6 |    0.01     38   6  P_Extra_Point_Frame6 script
粒子/动画帧        145.7  120195   6 |    0.02     38   6  P_Extra_Point_Frame3 script
粒子/动画帧        137.7  112913   6 |    0.01     38   6  P_Extra_Point_Frame4 script
玩法            110.4  203333   6 |   16.45 129476   6  P_Extra_Point_MF Script
加载            108.0     136   1 |   41.88    136   1  Levelinit_build
玩法             96.1  240580  11 |   10.64  78025  11  P_Modul_18_MF Script
玩法             85.7   65092   1 |    3.94  65093   1  Gameplay_Energy
声音/音乐          61.2   65100   1 |    0.00      0   0  Music_Manager
玩法             51.0   65242   1 |    0.20   1163   1  Event_handler
玩法             42.5   64251   1 |    4.20  64252   1  Gameplay_Events
天空/阴影/闪电       40.5   64372   1 |    0.00      0   0  Ball_Shadow
天空/阴影/闪电       40.1   65092   1 |    0.00      0   0  Gameplay_Sky
玩法             35.4  120609   2 |    0.87   4460   2  PC_TwoFlames_MF Script
天空/阴影/闪电       33.7   65092   1 |    4.18  65093   1  Gameplay_Blitz
加载             24.8      15   1 |    2.69     15   1  Loading_Manager
粒子/动画帧         23.8    8660   1 |    0.00      0   0  P_Extra_Life Anim Script
玩法             17.9    6166   1 |    1.08    229   1  PE_Balloon Script
天空/阴影/闪电       17.5   65092   1 |    1.06    960   1  Ball_LightningSphere
玩法             13.8   38288   4 |    2.22  38288   4  P_Modul_26_MF Script
玩法              9.3   26116   1 |    0.49   3357   1  P_Extra_Life_MF Script
粒子/动画帧          6.3    6713   2 |    0.01     11   2  PC_TwoFlames_CenterFlame script
玩法              4.8    3065   1 |    2.62   3065   1  AnimTrafo_MF Script
粒子/动画帧          4.5    3714   1 |    0.00      6   1  BallParticle_Frame script
粒子/动画帧          4.4    4530   2 |    0.00     12   2  PC_TwoFlames_SmallFlameB script
菜单/界面           4.3     841   1 |    0.17    841   1  Menu_Pause
粒子/动画帧          4.1    4530   2 |    0.01     12   2  PC_TwoFlames_SmallFlameA script
玩法              3.8    3870   4 |    1.07    242   4  P_Modul03_MF Script
玩法              3.5   13322   3 |    0.47    399   3  P_Modul_37_MF Script
粒子/动画帧          2.8    2970   6 |    0.02     30   6  P_Extra_Point_Frame0 script
玩法              2.6   10367   3 |    0.23    289   3  P_Modul_25 script
玩法              2.2    9598   1 |    0.06    381   1  PS_FourFlames_MF Script
菜单/界面           2.1     847   1 |    0.00      0   0  Menu_YesNo
粒子/动画帧          1.3    1386   2 |    0.00      1   1  PS_FourFlames_Flame_B script
玩法              1.3    1666   1 |    0.01     18   1  P_Extra_Point_Ball_HitFrame06 script
玩法              1.1    1667   1 |    0.00     18   1  P_Extra_Point_Ball_HitFrame03 script
玩法              1.1    1668   1 |    0.00     18   1  P_Extra_Point_Ball_HitFrame05 script
玩法              1.1    1446   1 |    0.00      0   0  Ball_ResetPieces_Wood
玩法              1.0    1476   1 |    0.00     16   1  P_Extra_Point_Ball_HitFrame04 script
玩法              1.0    1471   1 |    0.00     16   1  P_Extra_Point_Ball_HitFrame02 script
加载              0.0       1   1 |    1.32      1   1  P_Modul_25_Init
-- by category (ms): ours / theirs
  加载            133.0 /   46.03
  玩法            830.4 /   80.96
  声音/音乐         334.2 /    0.00
  菜单/界面         285.2 /    0.17
  天空/阴影/闪电      131.9 /    5.24
  粒子/动画帧       1163.3 /    0.13
```
