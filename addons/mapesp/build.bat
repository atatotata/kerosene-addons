@echo off
rem Builds MapEsp.asi, the Map ESP addon for stock Kerosene 0.11.0-alpha and later.
rem Override KEROSENE_INCLUDE (folder with kerosene_addon.h) and VICEHOOK_SDK (folder with inc\natives.h) via env.
setlocal
cd /d "%~dp0"
echo %CMDCMDLINE% | findstr /I /C:"/c " >nul && set "PAUSE_AT_END=1"
if "%KEROSENE_INCLUDE%"=="" set "KEROSENE_INCLUDE=%~dp0..\kerosene-pr-mapesp\include"
if "%VICEHOOK_SDK%"=="" set "VICEHOOK_SDK=%~dp0..\kerosene-0110\sdk\vicehook"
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
if not exist release mkdir release
set "VHLIBDIR="
if exist "%VICEHOOK_SDK%\ViceHook.lib" set "VHLIBDIR=%VICEHOOK_SDK%"
if exist "%VICEHOOK_SDK%\lib\ViceHook.lib" set "VHLIBDIR=%VICEHOOK_SDK%\lib"
if defined VHLIBDIR goto have_lib
lib /nologo /machine:x64 /def:"%VICEHOOK_SDK%\ViceHook.def" /out:build\ViceHook.lib >nul || goto fail
set "VHLIBDIR=%CD%\build"
:have_lib
cl /nologo /std:c++17 /O2 /EHsc /MT /LD /utf-8 /W4 /D_CRT_SECURE_NO_WARNINGS /I"%KEROSENE_INCLUDE%" /I"%VICEHOOK_SDK%\inc" /Fobuild\ MapEsp_Addon.cpp /Fe:build\MapEsp.asi /link /NOLOGO /LIBPATH:"%VHLIBDIR%" ViceHook.lib user32.lib
if errorlevel 1 goto fail
del build\MapEsp.exp build\MapEsp.lib 2>nul
copy /Y build\MapEsp.asi release\MapEsp.asi >nul
echo Built release\MapEsp.asi
goto done
:fail
echo Build stopped.
set "FAILED=1"
:done
if defined PAUSE_AT_END pause
if defined FAILED exit /b 1
exit /b 0
