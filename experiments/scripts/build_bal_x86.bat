@echo off
REM Ballanced x86p2002 studio host (TAS Studio's pinned BallanceMMO 275831ae + its patches and host), into our own --out.
setlocal
set BTS_VCPKG_ROOT=D:/repos/BallanceMMO/submodule/vcpkg
set BTS_VCPKG_INSTALLED_X64=D:/repos/BallanceMMO/build/vcpkg_installed
set BTS_VCPKG_INSTALLED_X86=D:/repos/BallanceMMO/build/physics-e2e-20260909/windows-baseline/x86-client/out/vcpkg_installed
set BTS_GTEST_DIR=D:/repos/BallanceMMO/build-agent/_deps/googletest-src
set BTS_YAMLCPP_DIR=D:/repos/BallanceMMO/build-agent/_deps/yaml-cpp-src
set BTS_NINJA=C:/Users/USERNAME/Downloads/ninja/ninja.exe
cd /d D:\repos\BallanceTASStudio
python -I engine/build/build_engine.py --flavour x86p2002 --out D:/repos/ck-engine-perf/bal_x86p2002 --jobs 8 > D:\repos\ck-engine-perf\build_bal_x86.log 2>&1
if errorlevel 1 (echo BAL86-FAILED & exit /b 1)
echo BUILD-BAL86-OK
endlocal
