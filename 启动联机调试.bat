@echo off
setlocal DisableDelayedExpansion
chcp 65001 >nul
title GalaxyHaven - 联机调试
set "GH_MODE=multiplayer"
set "GH_DEBUG_FLAG="
if /i "%~1"=="debug" set "GH_DEBUG_FLAG=--debug-window"
if /i "%~1"=="building" (
    title GalaxyHaven - 建造测试
    set "GH_MODE=building"
)
if not defined UE_ROOT (
    if exist "%~dp0..\ThirdPart\UnrealEngine\Engine\Binaries\Win64\UnrealEditor.exe" set "UE_ROOT=%~dp0..\ThirdPart\UnrealEngine"
)
set "PYTHONUTF8=1"
for %%P in (python3.14.exe py.exe python.exe) do (
    if exist "%%~$PATH:P" (
        "%%~$PATH:P" "%~dp0Scripts\workspace.py" run %GH_MODE% --seed 2026 %GH_DEBUG_FLAG%
        if errorlevel 1 goto failed
        exit /b 0
    )
)
echo 未找到 Python，请安装 Python 3.9 或更高版本并加入 PATH。
:failed
pause
exit /b 1
