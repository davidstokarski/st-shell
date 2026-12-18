@echo off
rem Copies every .vst3 next to this file into the folder all Windows DAWs search. Asks for administrator rights.
setlocal
set "DEST=%CommonProgramFiles%\VST3"
net session >nul 2>&1
if errorlevel 1 (
    echo Asking for administrator rights to write to "%DEST%"...
    set "SELF=%~f0"
    powershell -NoProfile -Command "Start-Process -Verb RunAs -FilePath $env:ComSpec -ArgumentList ('/c \"\"' + $env:SELF + '\"\"')"
    exit /b
)
if not exist "%DEST%" mkdir "%DEST%"
set FAILED=0
for /d %%P in ("%~dp0*.vst3") do (
    echo Installing %%~nxP
    if exist "%DEST%\%%~nxP" rmdir /s /q "%DEST%\%%~nxP"
    robocopy "%%~fP" "%DEST%\%%~nxP" /e /njh /njs /ndl /nfl /np >nul
    if errorlevel 8 set FAILED=1
)
echo.
if "%FAILED%"=="1" (echo Something could not be copied. Close your DAW and run this again.) else (echo Done. Restart or rescan plug-ins in your DAW.)
pause
