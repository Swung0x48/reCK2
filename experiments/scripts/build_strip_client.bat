@echo off
REM strip-presentation worktree build (SimTool + server)
setlocal
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
chcp 65001 >nul
set VSLANG=2052
set PATH=C:\Users\USERNAME\Downloads\ninja;%PATH%
set WT=D:\repos\BallanceMMO-strip
set DEPS=D:/repos/BallanceMMO/build-agent/_deps
if not exist %WT%\build-agent\CMakeCache.txt (
  "C:\Program Files\CMake\bin\cmake.exe" -S %WT% -B %WT%\build-agent -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo ^
    -DCMAKE_TOOLCHAIN_FILE=D:/repos/BallanceMMO/submodule/vcpkg/scripts/buildsystems/vcpkg.cmake ^
    -DVCPKG_TARGET_TRIPLET=x64-windows -DVCPKG_INSTALLED_DIR=D:/repos/BallanceMMO/build/vcpkg_installed -DVCPKG_MANIFEST_INSTALL=OFF ^
    -DFETCHCONTENT_SOURCE_DIR_BMMO_SDL3=%DEPS%/bmmo_sdl3-src -DFETCHCONTENT_SOURCE_DIR_GOOGLETEST=%DEPS%/googletest-src ^
    -DFETCHCONTENT_SOURCE_DIR_YAML-CPP=%DEPS%/yaml-cpp-src ^
    -DBUILD_SERVER=ON -DBUILD_CLIENT=OFF -DBMMO_BUILD_SIM=ON -DBMMO_BUILD_PHYSICS_RT=ON -DBMMO_PHYSICS_PORTABLE_MATH=ON ^
    -DBMMO_PHYSICS_FP_STRICT=ON -DBMMO_SERVER_TEST_FLAGS=ON -DBUILD_SERVER_TESTS=OFF
  if errorlevel 1 exit /b 2
)
"C:\Program Files\CMake\bin\cmake.exe" --build %WT%\build-agent --target BallanceMMOSimTool BallanceMMOServer BallanceMMOSessionClient
if errorlevel 1 exit /b 3
echo BUILD-OK
endlocal
