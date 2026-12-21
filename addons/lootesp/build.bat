@echo off
rem Builds LootEsp.asi (the Loot ESP addon for Kerosene). Output: build\LootEsp.asi
rem
rem Defaults use the copies vendored in this repo:
rem   include\             kerosene_addon.h (Kerosene addon API; fork 0.14.2 header, ABI 1.6 = stock 1.3 + World API tail; this addon declares ABI 1.1)
rem   third_party\vicehook  ViceHook SDK headers and import library (MIT, see its LICENSE/NOTICE.md)
rem Override with KEROSENE_INCLUDE and/or VICEHOOK_SDK if you keep them elsewhere.
rem   VICEHOOK_SDK must contain inc\natives.h and either lib\ViceHook.lib or ViceHook.def.
setlocal
cd /d "%~dp0"

if "%KEROSENE_INCLUDE%"=="" set "KEROSENE_INCLUDE=%~dp0include"
if "%VICEHOOK_SDK%"=="" set "VICEHOOK_SDK=%~dp0third_party\vicehook"

where cl >nul 2>&1 && goto have_cl
set "VCVARS="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto no_vswhere
setlocal EnableDelayedExpansion
for /f "usebackq delims=" %%I in (`""!VSWHERE!" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath"`) do if exist "%%I\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%%I\VC\Auxiliary\Build\vcvars64.bat"
endlocal & set "VCVARS=%VCVARS%"
:no_vswhere
if not defined VCVARS (echo Visual Studio's C++ compiler was not found. & goto fail)
call "%VCVARS%" >nul
where cl >nul 2>&1 || (echo cl.exe is still not available. & goto fail)
:have_cl

if not exist "%VICEHOOK_SDK%\inc\natives.h" (echo Can't find "%VICEHOOK_SDK%\inc\natives.h" & goto fail)
if not exist "%KEROSENE_INCLUDE%\kerosene_addon.h" (echo Can't find "%KEROSENE_INCLUDE%\kerosene_addon.h" & goto fail)
if not exist build mkdir build

set "VHLIBDIR="
if exist "%VICEHOOK_SDK%\ViceHook.lib" set "VHLIBDIR=%VICEHOOK_SDK%"
if exist "%VICEHOOK_SDK%\lib\ViceHook.lib" set "VHLIBDIR=%VICEHOOK_SDK%\lib"
if defined VHLIBDIR goto have_lib
if not exist "%VICEHOOK_SDK%\ViceHook.def" (echo Can't find a ViceHook import library or ViceHook.def in "%VICEHOOK_SDK%" & goto fail)
lib /nologo /machine:x64 /def:"%VICEHOOK_SDK%\ViceHook.def" /out:build\ViceHook.lib >nul || goto fail
set "VHLIBDIR=%CD%\build"
:have_lib

cl /nologo /std:c++17 /O2 /EHsc /MT /LD /utf-8 /W4 /D_CRT_SECURE_NO_WARNINGS /I"%KEROSENE_INCLUDE%" /I"%VICEHOOK_SDK%\inc" /Isrc /Fobuild\ src\lootesp.cpp src\lootcore.cpp src\game.cpp /Fe:build\LootEsp.asi /link /NOLOGO /Brepro /LIBPATH:"%VHLIBDIR%" ViceHook.lib user32.lib
if errorlevel 1 goto fail
del build\LootEsp.exp build\LootEsp.lib 2>nul
echo Built build\LootEsp.asi
endlocal & exit /b 0

:fail
echo Build stopped.
endlocal & exit /b 1
