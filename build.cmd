@echo off
rem Builds build\kingpin.exe with MSVC 14.x (VS 2022 Build Tools) through CMake (CMakeLists.txt, preset win32-release).
rem   build.cmd [-DNAME=VALUE...]   configure (the options go to CMake) and build
rem   build.cmd clean               delete build\ (CMake's build tree build\cmake-win32 included)
rem   build.cmd nmake [clean]       the same with engine.mak
rem The build tree is build\cmake-win32; kingpin.exe, .pdb and .map are copied to build\ and the build identity header
rem to build\gen\kp_build.h, where the makefile puts them. The renderer is built by ref_gl\build.cmd.
setlocal
cd /d "%~dp0"
if /i "%~1"=="nmake" goto nmake
if /i "%~1"=="clean" goto clean
call tools\vc14env.cmd cmake --preset win32-release -DKP_BUILDID_OVERRIDE= %*
if errorlevel 1 exit /b 1
cmake --build --preset win32-release --target kingpin
if errorlevel 1 exit /b 1
set "T=build\cmake-win32"
for %%f in (kingpin.exe kingpin.pdb kingpin.map) do cmake -E copy_if_different "%T%\%%f" "build\%%f" || exit /b 1
cmake -E copy_if_different "%T%\gen\kp_build.h" "build\gen\kp_build.h"
exit /b %errorlevel%
:clean
if exist build rmdir /s /q build
exit /b 0
:nmake
for /f "tokens=1,*" %%a in ("%*") do call tools\vc14env.cmd nmake /nologo /f engine.mak %%b
exit /b %errorlevel%
