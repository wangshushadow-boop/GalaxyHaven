@echo off
setlocal DisableDelayedExpansion
chcp 65001 >nul
if not defined UE_ROOT (
    set "UE_ROOT=%~dp0..\UnrealEngine"
    if exist "%~dp0..\ThirdPart\UnrealEngine\Engine\Binaries\Win64\UnrealEditor.exe" set "UE_ROOT=%~dp0..\ThirdPart\UnrealEngine"
)
set "EDITOR=%UE_ROOT%\Engine\Binaries\Win64\UnrealEditor.exe"
if not exist "%EDITOR%" (
    echo 未找到 UnrealEditor.exe，请检查 UE_ROOT 或编译引擎。
    goto failed
)
if not exist "%~dp0GalaxyHaven.uproject" (
    echo 请把此脚本放在 GalaxyHaven.uproject 所在目录。
    goto failed
)
start "" /D "%~dp0." "%EDITOR%" "%~dp0GalaxyHaven.uproject" /Engine/Maps/Entry?GalaxySeed=2026 -game -d3d11 -windowed -ResX=1280 -ResY=800
if not errorlevel 1 exit /b 0
echo 启动失败，请检查引擎和项目路径。
:failed
pause
exit /b 1
