@echo off
rem Builds WorldTimers.asi, the World Timers addon for Kerosene (0.14.5-alpha or newer; the reset actions need the
rem custom fork with the World API 1.6 world_timers_reset field, fork ABI 1.12). Uses the vendored addon header and ViceHook SDK by default. Override
rem KEROSENE_INCLUDE (folder with kerosene_addon.h) and VICEHOOK_SDK (folder with inc\natives.h) via env.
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
if not exist "%VICEHOOK_SDK%\inc\natives.h" (echo Can't find %VICEHOOK_SDK%\inc\natives.h & goto fail)
if not exist "%KEROSENE_INCLUDE%\kerosene_addon.h" (echo Can't find %KEROSENE_INCLUDE%\kerosene_addon.h & goto fail)
if not exist build mkdir build
set "VHLIBDIR="
if exist "%VICEHOOK_SDK%\lib\ViceHook.lib" set "VHLIBDIR=%VICEHOOK_SDK%\lib"
if exist "%VICEHOOK_SDK%\ViceHook.lib" set "VHLIBDIR=%VICEHOOK_SDK%"
if defined VHLIBDIR goto have_lib
if not exist "%VICEHOOK_SDK%\ViceHook.def" (echo Can't find a ViceHook import library or ViceHook.def in %VICEHOOK_SDK% & goto fail)
lib /nologo /machine:x64 /def:"%VICEHOOK_SDK%\ViceHook.def" /out:build\ViceHook.lib >nul || goto fail
set "VHLIBDIR=%CD%\build"
:have_lib
rem /W4: the addon compiles with no warnings. /Brepro: the same source builds the same WorldTimers.asi byte for byte.
cl /nologo /std:c++17 /O2 /EHsc /MT /LD /utf-8 /W4 /Brepro /D_CRT_SECURE_NO_WARNINGS /I"%KEROSENE_INCLUDE%" /I"%VICEHOOK_SDK%\inc" /Fobuild\ src\worldtimers_addon.cpp /Fe:build\WorldTimers.asi /link /NOLOGO /Brepro /LIBPATH:"%VHLIBDIR%" ViceHook.lib user32.lib
if errorlevel 1 goto fail
del build\WorldTimers.exp build\WorldTimers.lib 2>nul
echo Built build\WorldTimers.asi
goto done
:fail
echo Build stopped.
set "FAILED=1"
:done
if defined FAILED exit /b 1
exit /b 0
