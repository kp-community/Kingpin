@rem Runs a command with the Visual Studio 2022 Build Tools x86 compiler (MSVC 14.44) and Windows SDK 10.0.26100 set up.
@rem build.cmd runs nmake through it.
@rem Override VCT / WSDK / WV for another installation.
@if "%VCT%"=="" set "VCT=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.44.35207"
@if "%WSDK%"=="" set "WSDK=C:\Program Files (x86)\Windows Kits\10"
@if "%WV%"=="" set "WV=10.0.26100.0"
@if not exist "%VCT%\bin\Hostx64\x86\cl.exe" goto nocl
@set "PATH=%VCT%\bin\Hostx64\x86;%VCT%\bin\Hostx64\x64;%WSDK%\bin\%WV%\x64;%PATH%"
@set "INCLUDE=%VCT%\include;%WSDK%\Include\%WV%\ucrt;%WSDK%\Include\%WV%\um;%WSDK%\Include\%WV%\shared"
@set "LIB=%VCT%\lib\x86;%WSDK%\Lib\%WV%\ucrt\x86;%WSDK%\Lib\%WV%\um\x86"
@%*
@exit /b %errorlevel%
:nocl
@echo vc14env: no compiler under "%VCT%" 1>&2
@exit /b 1
