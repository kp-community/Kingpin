@echo off
rem Builds build\ref_gl\ref_gl.dll with MSVC 14.x (VS 2022 Build Tools), see refgl.mak.
rem   build.cmd            (or: build.cmd clean)
setlocal
cd /d "%~dp0"
call tools\vc14env.cmd nmake /nologo /f refgl.mak %*
