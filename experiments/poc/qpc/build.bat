@echo off
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d D:\repos\ck-engine-perf\poc\qpc
cl /nologo /O2 qpc.c >nul
qpc.exe
