@echo off
rem Double-click this: it builds PrepareGame.exe from the sources beside it when it is not there yet, and starts it.
set "EXE=%~dp0..\..\build\prepare_game\PrepareGame.exe"
if exist "%EXE%" goto start
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0build.ps1"
if errorlevel 1 goto failed
:start
start "" "%EXE%" %*
exit /b 0
:failed
echo.
echo PrepareGame.exe could not be built. The messages above say why.
pause
exit /b 1
