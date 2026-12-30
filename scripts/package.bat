@echo off
rem Builds Son and puts an installer and a zip that needs no installing into dist\.
rem Needs Inno Setup 6: set ISCC to its ISCC.exe, or have it installed or in external\InnoSetup.
setlocal
set ROOT=%~dp0..
call "%~dp0build.bat" Release || exit /b 1
for /f "tokens=3 delims= " %%v in ('findstr /b /c:"project(Son VERSION" "%ROOT%\CMakeLists.txt"') do set VERSION=%%v
if "%VERSION%"=="" (echo The version was not found in CMakeLists.txt & exit /b 1)

if "%ISCC%"=="" for %%p in ("%ROOT%\external\InnoSetup\ISCC.exe" "%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe" "%ProgramFiles(x86)%\Inno Setup 6\ISCC.exe") do if exist %%p set ISCC=%%~p
if "%ISCC%"=="" (echo Inno Setup 6 was not found: https://jrsoftware.org/isinfo.php & exit /b 1)

set STAGE=%ROOT%\build-Release\package\Son
if exist "%STAGE%" rmdir /s /q "%STAGE%"
mkdir "%STAGE%\Licenses" || exit /b 1
set BUILT=%ROOT%\build-Release\Source\Son_artefacts\Release
copy /y "%BUILT%\Son.exe" "%STAGE%" >nul || exit /b 1
copy /y "%BUILT%\SonPluginScan.exe" "%STAGE%" >nul || exit /b 1

copy /y "%ROOT%\LICENSE" "%STAGE%\Licenses\Son (AGPLv3).txt" >nul || exit /b 1
(echo Son %VERSION%, Copyright ^(C^) 2026 leroyray& echo.& echo Free software under the GNU Affero General Public License, version 3, without any warranty.& echo See "Licenses\Son (AGPLv3).txt". The source is at https://github.com/leroyray/Son) > "%STAGE%\README.txt"

rem The texts that the licences of Son's parts ask to be passed on. external\ or CMake's own downloads have them.
call :licence JUCE juce LICENSE.md "JUCE.md" || exit /b 1
call :licence JUCE juce modules\juce_audio_processors_headless\format_types\VST3_SDK\LICENSE.txt "VST3 SDK.txt" || exit /b 1
call :licence signalsmith-stretch signalsmith-stretch LICENSE.txt "Signalsmith Stretch.txt" || exit /b 1
call :licence signalsmith-linear signalsmith-linear LICENSE.txt "Signalsmith Linear.txt" || exit /b 1
copy /y "%ROOT%\Resources\Fonts\OFL.txt" "%STAGE%\Licenses\JetBrains Mono.txt" >nul || exit /b 1

if not exist "%ROOT%\dist" mkdir "%ROOT%\dist"
"%ISCC%" /Qp /DVersion=%VERSION% "%ROOT%\installer\Son.iss" || exit /b 1
if exist "%ROOT%\dist\Son-%VERSION%-Portable.zip" del "%ROOT%\dist\Son-%VERSION%-Portable.zip"
"%SystemRoot%\System32\tar.exe" -a -c -f "%ROOT%\dist\Son-%VERSION%-Portable.zip" -C "%STAGE%\.." Son || exit /b 1
echo Son %VERSION% is in dist\
exit /b 0

:licence
if exist "%ROOT%\external\%~1\%~3" (copy /y "%ROOT%\external\%~1\%~3" "%STAGE%\Licenses\%~4" >nul & exit /b)
copy /y "%ROOT%\build-Release\_deps\%~2-src\%~3" "%STAGE%\Licenses\%~4" >nul && exit /b 0
echo The licence of %~1 was not found & exit /b 1
