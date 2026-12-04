@echo off
rem Build Awake - dual release artifacts: Awake_x64.exe + Awake_x86.exe
rem (x86 is a real release target: owner has 32-bit Windows test environments)
rem Awake.exe kept as x64 alias copy
setlocal
rem Auto-locate Visual Studio via vswhere (works locally and on CI runners)
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VCDIR="
if exist "%VSWHERE%" (
  for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2^>nul`) do set "VCDIR=%%i"
)
if not defined VCDIR set "VCDIR=D:\Program Files\Microsoft Visual Studio\18\Community"
if not exist "%VCDIR%\VC\Auxiliary\Build\vcvarsall.bat" set "VCDIR=D:\Program Files\Microsoft Visual Studio\2022\Community"

call "%VCDIR%\VC\Auxiliary\Build\vcvarsall.bat" x64 >nul 2>&1
if errorlevel 1 (
  echo [ERROR] cannot locate vcvarsall.bat
  exit /b 1
)

rem per-arch VERSIONINFO (default res = x64 tag, /D ARCH_X86 = x86 tag)
rc /nologo /fo awake_x64.res awake.rc
if errorlevel 1 goto :fail
rc /nologo /d ARCH_X86 /fo awake_x86.res awake.rc
if errorlevel 1 goto :fail

rem ---- x64 ----
cl /nologo /O1 /GS- /W3 /c /Foawake_x64.obj awake.c
if errorlevel 1 goto :fail
link /nologo /SUBSYSTEM:WINDOWS /NODEFAULTLIB /OUT:Awake_x64.exe awake_x64.obj awake_x64.res kernel32.lib user32.lib shell32.lib
if errorlevel 1 goto :fail

rem ---- x86 (cross from x64 host) ----
call "%VCDIR%\VC\Auxiliary\Build\vcvarsall.bat" x64_x86 >nul 2>&1
if errorlevel 1 goto :failx86tool
cl /nologo /O1 /GS- /W3 /c /Foawake_x86.obj awake.c
if errorlevel 1 goto :fail
link /nologo /SUBSYSTEM:WINDOWS /NODEFAULTLIB /OUT:Awake_x86.exe awake_x86.obj awake_x86.res kernel32.lib user32.lib shell32.lib
if errorlevel 1 goto :fail

rem Awake.exe kept as x64 alias for convenience
copy /y Awake_x64.exe Awake.exe >nul

rem optional validation tools (x64 host)
if not exist out\bin mkdir out\bin
cl /nologo /O2 /Fe:out\bin\iconprobe.exe tools\iconprobe.c user32.lib gdi32.lib shell32.lib >nul 2>&1
cl /nologo /O2 /Fe:out\bin\closemsg.exe tools\closemsg.c user32.lib >nul 2>&1

echo BUILD OK
dir Awake_x64.exe | find "Awake_x64.exe"
dir Awake_x86.exe | find "Awake_x86.exe"
exit /b 0

:failx86tool
echo [WARN] x86 toolchain missing, built x64 only
exit /b 0

:fail
echo BUILD FAILED
exit /b 1
