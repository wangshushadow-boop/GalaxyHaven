@echo off
setlocal DisableDelayedExpansion
chcp 65001 >nul
title GalaxyHaven
if not defined UE_ROOT (
    if exist "%~dp0..\ThirdPart\UnrealEngine\Engine\Binaries\Win64\UnrealEditor.exe" set "UE_ROOT=%~dp0..\ThirdPart\UnrealEngine"
)
set "PYTHONUTF8=1"
for %%P in (python3.14.exe py.exe python.exe) do (
    if exist "%%~$PATH:P" (
        "%%~$PATH:P" "%~dp0Scripts\workspace.py" run play --build-if-needed --all-items --clients ask --seed 2026
        if not errorlevel 1 exit /b 0
        pause
        exit /b 1
    )
)
echo 未找到 Python，请安装 Python 3.9 或更高版本并加入 PATH。
pause
exit /b 1
