@echo off
rem Builds build\kingpin.exe with MSVC 14.x (VS 2022 Build Tools), see engine.mak.
rem   build.cmd            (or: build.cmd clean)
setlocal
cd /d "%~dp0"
call tools\vc14env.cmd nmake /nologo /f engine.mak %*
