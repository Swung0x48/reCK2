@echo off
REM Clean ballance-tas build (origin/main 990448c) for the timing comparison: plain release + runtime-profile release.
setlocal
set W=D:\repos\ck-engine-perf
cd /d %W%\ballance-tas
cargo build --release --offline -j 12 -p ballance-tas --features virtools > %W%\build_tas_plain.log 2>&1
if errorlevel 1 (echo PLAIN-FAILED & exit /b 1)
copy /y target\release\ballance-tas.exe %W%\bt_plain.exe >nul
cargo build --release --offline -j 12 -p ballance-tas --features virtools,runtime-profile > %W%\build_tas_prof.log 2>&1
if errorlevel 1 (echo PROF-FAILED & exit /b 2)
copy /y target\release\ballance-tas.exe %W%\bt_prof.exe >nul
echo BUILD-TAS-OK
endlocal
