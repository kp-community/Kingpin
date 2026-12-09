@echo off
rem Builds build\ref_gl\ref_gl.dll with MSVC 14.x (VS 2022 Build Tools): the ref_gl target of the repository's CMake
rem build (..\CMakeLists.txt, preset win32-release, target ref_gl), in the engine's build tree ..\build\cmake-win32.
rem   build.cmd [-DNAME=VALUE...]   configure (the options go to CMake; KP_BUILDID_OVERRIDE applies to this run only) and build
rem   build.cmd clean               delete build\
rem ref_gl.dll, .pdb, .map, .lib and .exp are copied to build\ref_gl\ and the build identity header to build\ref_gl\gen\.
setlocal
cd /d "%~dp0.."
if /i "%~1"=="clean" goto clean
rem as in ..\build.cmd, the compiler environment vc14env.cmd sets up stays for the build below
call tools\vc14env.cmd cmake --preset win32-release -DKP_BUILDID_OVERRIDE= %*
if errorlevel 1 exit /b 1
cmake --build --preset win32-release --target ref_gl
if errorlevel 1 exit /b 1
set "T=build\cmake-win32\ref_gl"
set "D=ref_gl\build\ref_gl"
for %%e in (dll pdb map lib exp) do cmake -E copy_if_different "%T%\ref_gl.%%e" "%D%\ref_gl.%%e" || exit /b 1
cmake -E copy_if_different "%T%\gen\ref_build.h" "%D%\gen\ref_build.h"
exit /b %errorlevel%
:clean
if exist ref_gl\build rmdir /s /q ref_gl\build
exit /b 0
