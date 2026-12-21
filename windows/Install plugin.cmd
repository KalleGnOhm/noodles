@echo off
rem Copies the plugin into Windows' standard VST3 folder, where DAWs look for plugins.
rem A folder given as an argument is used instead, without asking for administrator rights.
set "dest=%~1"
if defined dest goto copy
set "dest=%CommonProgramFiles%\VST3"
net session >nul 2>&1 && goto copy
set "self=%~f0"
echo Windows will ask for permission to write to %dest%
powershell -NoProfile -Command "Start-Process -Verb RunAs -FilePath $env:self"
exit /b

:copy
xcopy /e /i /y /q "%~dp0vst3\SoftNorns.vst3" "%dest%\SoftNorns.vst3"
if errorlevel 1 (
    echo.
    echo Not installed. Close your DAW and try again.
) else (
    echo.
    echo Installed in %dest%
    echo Start SoftNorns first, then your DAW.
)
pause
