@echo off
setlocal EnableExtensions
rem Builds skp2gltf.exe (standalone, static CRT) with MSVC 2015+.
rem Usage: build.cmd [--dev] [--dist]
rem   --dev   also build skp_probe.exe (SDK diagnostics, not shipped)
rem   --dist  also assemble dist\skp2gltf-win64\ + dist\skp2gltf-win64.zip

set "ROOT=%~dp0"
if "%ROOT:~-1%"=="\" set "ROOT=%ROOT:~0,-1%"
set "VCENV="
set "VCARGS="
set "WANT_DEV=0"
set "WANT_DIST=0"
set "ARGS= %* "
echo %ARGS% | findstr /i /c:" --dev " >nul && set "WANT_DEV=1"
echo %ARGS% | findstr /i /c:" --dist " >nul && set "WANT_DIST=1"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :try_vs2015
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call :take_vcvars "%%i\VC\Auxiliary\Build\vcvars64.bat"
if defined VCENV goto :have_env

:try_vs2015
set "VS2015=%ProgramFiles(x86)%\Microsoft Visual Studio 14.0\VC\vcvarsall.bat"
if not exist "%VS2015%" goto :no_env
set "VCENV=%VS2015%"
set "VCARGS=amd64"
goto :have_env

:take_vcvars
if exist "%~1" set "VCENV=%~1"
exit /b 0

:no_env
echo [skp2gltf] ERROR: MSVC build environment not found.
exit /b 1

:have_env
if defined VCARGS call "%VCENV%" %VCARGS% >nul
if not defined VCARGS call "%VCENV%" >nul
if errorlevel 1 goto :env_failed

if not exist "%ROOT%\build" mkdir "%ROOT%\build"
pushd "%ROOT%"
cl /nologo /O2 /MT /EHsc /source-charset:utf-8 /execution-charset:utf-8 /std:c++14 /DNDEBUG /W3 ^
  /I "third_party\sketchup-sdk\include" /I "third_party\stb" ^
  /Fo:build\ /Fe:build\skp2gltf.exe ^
  src\main.cpp src\convert.cpp src\gltf_writer.cpp src\util.cpp src\png_encode.cpp ^
  /link /LIBPATH:"third_party\sketchup-sdk\lib" SketchUpAPI.lib
if errorlevel 1 goto :build_failed
echo [skp2gltf] build ok: %ROOT%\build\skp2gltf.exe

if "%WANT_DEV%"=="1" (
  cl /nologo /O2 /MT /EHsc /source-charset:utf-8 /execution-charset:utf-8 /std:c++14 /DNDEBUG /W3 ^
    /I "third_party\sketchup-sdk\include" ^
    /Fo:build\probe.obj /Fe:build\skp_probe.exe src\probe.cpp ^
    /link /LIBPATH:"third_party\sketchup-sdk\lib" SketchUpAPI.lib
  if errorlevel 1 goto :build_failed
  echo [skp2gltf] dev probe ok: %ROOT%\build\skp_probe.exe
)
popd

if "%WANT_DIST%"=="1" (
  call "%ROOT%\make_dist.cmd"
  exit /b %ERRORLEVEL%
)
exit /b 0

:env_failed
echo [skp2gltf] ERROR: failed to initialize MSVC environment.
exit /b 1

:build_failed
popd
echo [skp2gltf] build FAILED
exit /b 1
