@echo off
rem Usage: scripts\build.bat [Release^|Debug^|Asan] [target]
setlocal
set CFG=%~1
if "%CFG%"=="" set CFG=Release
set TARGET=%~2
if "%TARGET%"=="" set TARGET=all
if "%JOBS%"=="" set JOBS=3
set ROOT=%~dp0..
set VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set VS=%%i
if "%VS%"=="" (echo Visual Studio 2022 with the C++ workload was not found & exit /b 1)
if "%VSCMD_VER%"=="" call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
set TYPE=%CFG%
set EXTRA=
if /i "%CFG%"=="Asan" (set TYPE=RelWithDebInfo& set EXTRA=-DSON_ASAN=ON)
cmake -S "%ROOT%" -B "%ROOT%\build-%CFG%" -G Ninja -DCMAKE_BUILD_TYPE=%TYPE% %EXTRA% || exit /b 1
cmake --build "%ROOT%\build-%CFG%" --target %TARGET% -j %JOBS% -- -k 0 || exit /b 1
