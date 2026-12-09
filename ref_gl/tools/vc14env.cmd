@rem Runs a command with the Visual Studio 2022 Build Tools x86 compiler (MSVC 14.44) and Windows SDK 10.0.26100 set up,
@rem and the Build Tools' CMake and Ninja on PATH. build.cmd runs CMake through it.
@rem   vc14env.cmd [x64] COMMAND...    x64: the x64 compiler and libraries instead of x86
@rem Override VCT / WSDK / WV / VSCMAKE / VSNINJA for another installation.
@if "%VCT%"=="" set "VCT=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.44.35207"
@if "%WSDK%"=="" set "WSDK=C:\Program Files (x86)\Windows Kits\10"
@if "%WV%"=="" set "WV=10.0.26100.0"
@if "%VSCMAKE%"=="" set "VSCMAKE=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin"
@if "%VSNINJA%"=="" set "VSNINJA=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja"
@if /i "%~1"=="x64" goto x64
@if not exist "%VCT%\bin\Hostx64\x86\cl.exe" goto nocl
@set "PATH=%VCT%\bin\Hostx64\x86;%VCT%\bin\Hostx64\x64;%WSDK%\bin\%WV%\x64;%PATH%"
@set "INCLUDE=%VCT%\include;%WSDK%\Include\%WV%\ucrt;%WSDK%\Include\%WV%\um;%WSDK%\Include\%WV%\shared"
@set "LIB=%VCT%\lib\x86;%WSDK%\Lib\%WV%\ucrt\x86;%WSDK%\Lib\%WV%\um\x86"
@if exist "%VSCMAKE%\cmake.exe" set "PATH=%VSCMAKE%;%PATH%"
@if not exist "%VSCMAKE%\cmake.exe" echo vc14env: warning: no cmake.exe in "%VSCMAKE%"; using the one on PATH, if any 1>&2
@if exist "%VSNINJA%\ninja.exe" set "PATH=%VSNINJA%;%PATH%"
@if not exist "%VSNINJA%\ninja.exe" echo vc14env: warning: no ninja.exe in "%VSNINJA%"; using the one on PATH, if any 1>&2
@%*
@exit /b %errorlevel%
:x64
@if not exist "%VCT%\bin\Hostx64\x64\cl.exe" goto nocl
@set "PATH=%VCT%\bin\Hostx64\x64;%WSDK%\bin\%WV%\x64;%PATH%"
@set "INCLUDE=%VCT%\include;%WSDK%\Include\%WV%\ucrt;%WSDK%\Include\%WV%\um;%WSDK%\Include\%WV%\shared"
@set "LIB=%VCT%\lib\x64;%WSDK%\Lib\%WV%\ucrt\x64;%WSDK%\Lib\%WV%\um\x64"
@if exist "%VSCMAKE%\cmake.exe" set "PATH=%VSCMAKE%;%PATH%"
@if exist "%VSNINJA%\ninja.exe" set "PATH=%VSNINJA%;%PATH%"
@for /f "tokens=1,*" %%a in ("%*") do @%%b
@exit /b %errorlevel%
:nocl
@echo vc14env: no compiler under "%VCT%" 1>&2
@exit /b 1
