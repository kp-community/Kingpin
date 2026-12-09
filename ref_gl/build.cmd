@echo off
rem Builds build\ref_gl\ref_gl.dll with MSVC 14.x (VS 2022 Build Tools) through CMake (CMakeLists.txt).
rem   build.cmd [-DNAME=VALUE...]   configure (the options go to CMake) and build
rem   build.cmd clean               delete build\ (CMake's build tree build\cmake-win32 included)
rem   build.cmd nmake [clean]       the same with refgl.mak
rem The build tree is build\cmake-win32; ref_gl.dll, .pdb, .map, .lib and .exp go to build\ref_gl\ and the build
rem identity header is copied to build\ref_gl\gen\ref_build.h, where the makefile puts them.
setlocal
cd /d "%~dp0"
if /i "%~1"=="nmake" goto nmake
if /i "%~1"=="clean" goto clean
call tools\vc14env.cmd cmake -G Ninja -S . -B build\cmake-win32 -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=cl -DKP_BUILDID_OVERRIDE= %*
if errorlevel 1 exit /b 1
cmake --build build\cmake-win32
if errorlevel 1 exit /b 1
cmake -E copy_if_different build\cmake-win32\gen\ref_build.h build\ref_gl\gen\ref_build.h
exit /b %errorlevel%
:clean
if exist build rmdir /s /q build
exit /b 0
:nmake
for /f "tokens=1,*" %%a in ("%*") do call tools\vc14env.cmd nmake /nologo /f refgl.mak %%b
exit /b %errorlevel%
