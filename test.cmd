@echo off
setlocal EnableExtensions DisableDelayedExpansion
title Zorn Vulkan 282
set "app=%ProgramFiles%\ZornVK282"
set "out=%LOCALAPPDATA%\ZornVK282"
set "svc=HKLM\SYSTEM\CurrentControlSet\Services\ZornDwm280"
if not exist "%out%\" mkdir "%out%"
if not exist "%out%\" goto :missing
if not exist "%app%\ZornVk.exe" goto :missing
cd /d "%app%" || goto :missing
:newlog
set "log=%out%\Run-%RANDOM%-%RANDOM%.txt"
if exist "%log%" goto :newlog
>"%log%" echo Zorn Vulkan 282 %DATE% %TIME%
if errorlevel 1 goto :missing
echo Zorn Vulkan 282 on G280. Watch the moving triangle. Keep windows uncovered. B8 shows sharp and smooth checks. B9 shows two overlapping panels.
echo Log "%log%"
set "VK_LOADER_DEBUG=error,warn,driver"
set "VK_LOADER_LAYERS_DISABLE=~implicit~"
set "VK_DRIVER_FILES="
set "VK_ICD_FILENAMES="
set "VK_ADD_DRIVER_FILES="
set "ZORN_VK_WINDOW_PROBE="
set "ZORN_DIRECT=1"
set "ZORN_VK_FLIP="
set "ZORN_VK_CAPTURE=1"
set "manifest=skipped"
call :snapshot before
echo [1/2] A - Direct loader, desktop composition ...
>>"%log%" echo direct.begin %TIME%
"%app%\ZornVk.exe" --guard >>"%log%" 2>&1
set "direct=%errorlevel%"
>>"%log%" echo direct.exit=%direct% %TIME%
if "%direct%"=="0" goto :manifest
if "%direct%"=="14" goto :manifest
if "%direct%"=="17" goto :manifest
if "%direct%"=="120" goto :manifest
for %%c in (60 61 62 63 64 123) do if "%direct%"=="%%c" goto :manifest
goto :done
:manifest
echo [2/2] B - JSON loader, desktop composition ...
set "ZORN_VK_WINDOW_PROBE=1"
set "ZORN_DIRECT=0"

set "VK_DRIVER_FILES=%app%\zorn.json"
>>"%log%" echo manifest.begin %TIME%
"%app%\ZornVk.exe" --guard >>"%log%" 2>&1
set "manifest=%errorlevel%"
>>"%log%" echo manifest.exit=%manifest% %TIME%
:done
call :snapshot after
echo Direct exit %direct%    Manifest exit %manifest%
if not "%direct%-%manifest%"=="0-0" goto :failed
findstr /C:"vk.advanced.end " "%log%"
echo PASS - both routes completed. SKIP means unavailable on this D3D driver. Check physical screen too, especially A1 A3 and B8 B9.
>>"%log%" echo result=PASS
pause
exit /b 0
:failed
echo STOP - keep the log and return to Android. Do not rerun.
>>"%log%" echo result=STOP
pause
exit /b 1
:missing
echo STOP - app directory or log directory unavailable.
pause
exit /b 2
:snapshot
>>"%log%" echo G280 %1 %TIME%
for %%v in (ShaderPool274 Domains267 Roots267 DisplayIrq267 Runtime266 Health266 DmaBoundary Traffic Errors Geometry280 Routes280 Client280 WindowsPlanes Attachments266) do reg.exe query "%svc%" /v %%v >>"%log%" 2>nul
exit /b 0
