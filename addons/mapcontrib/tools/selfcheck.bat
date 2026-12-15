@echo off
rem Builds and runs the URL-construction self-check (tools\url_selfcheck.cpp) into build\url_selfcheck.exe.
setlocal
cd /d "%~dp0.."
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
if not exist build mkdir build
if not exist build\ViceHook.lib (if exist third_party\vicehook\lib\ViceHook.lib copy /y third_party\vicehook\lib\ViceHook.lib build\ViceHook.lib >nul)
cl /nologo /std:c++17 /O2 /EHsc /MT /utf-8 /W4 /D_CRT_SECURE_NO_WARNINGS /DMAPCONTRIB_SELFCHECK /Iinclude /Ithird_party\vicehook\inc /Fobuild\ /Fe:build\url_selfcheck.exe tools\url_selfcheck.cpp /link /NOLOGO /LIBPATH:third_party\vicehook\lib ViceHook.lib
if errorlevel 1 goto fail
del build\url_selfcheck.exp build\url_selfcheck.lib build\url_selfcheck.obj 2>nul
build\url_selfcheck.exe
if errorlevel 1 goto fail
goto done
:fail
echo Self-check stopped.
set "FAILED=1"
:done
if defined FAILED exit /b 1
exit /b 0
