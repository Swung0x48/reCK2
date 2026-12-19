@echo off
call "C:/Program Files/Microsoft Visual Studio/18/Community/VC/Auxiliary/Build/vcvarsall.bat" amd64_x86 >nul || exit /b 4
set VSLANG=1033
cmake --build D:\repos\ck-engine-perf\bal_x86p2002\build --target BallanceMMOSimTool -- -j 8 > "D:\repos\ck-engine-perf\rebuild_bal_x86.log" 2>&1 || (echo REBUILD-FAILED & exit /b 2)
copy /y D:\repos\ck-engine-perf\bal_x86p2002\build\BallanceMMOServer\BallanceMMOSimTool.exe D:\repos\ck-engine-perf\bal86_diag.exe >nul
echo REBUILD-OK
