@echo off
setlocal DisableDelayedExpansion
chcp 65001 >nul
title GalaxyHaven
echo.
echo   本机全物品测试，按 Tab 查看背包
echo   [1]  启动一个客户端
echo   [2]  启动两个客户端，连接同一颗星球
echo.
setlocal EnableDelayedExpansion
:choose
set "answer=1"
set /p "answer=请选择客户端数量，直接回车默认 1 个："
set "clients="
if "!answer!"=="1" set "clients=1"
if "!answer!"=="2" set "clients=2"
if not defined clients (
    echo 请输入 1 或 2。
    goto choose
)
setlocal DisableDelayedExpansion
if not defined UE_ROOT (
    if exist "%~dp0..\ThirdPart\UnrealEngine\Engine\Binaries\Win64\UnrealEditor.exe" set "UE_ROOT=%~dp0..\ThirdPart\UnrealEngine"
)
set "PYTHONUTF8=1"
for %%P in (python3.14.exe py.exe python.exe) do (
    if exist "%%~$PATH:P" (
        "%%~$PATH:P" "%~dp0Scripts\workspace.py" run play --build-if-needed --all-items --clients %clients% --seed 2026
        if errorlevel 1 goto failed
        exit /b 0
    )
)
echo 未找到 Python，请安装 Python 3.9 或更高版本并加入 PATH。
:failed
pause
exit /b 1
