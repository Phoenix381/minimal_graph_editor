@echo off
rem Build the graph editor for Windows with MSVC (Visual Studio).
rem
rem   build-win.cmd        - x64 and x86
rem   build-win.cmd x64    - x64 only
rem   build-win.cmd x86    - x86 only
rem
rem Requires Visual Studio with the C++ workload and CMake in PATH.
rem FLTK 1.4.5 is downloaded and built automatically.
rem Output: dist\graph-x64.exe, dist\graph-x86.exe.
setlocal EnableExtensions
cd /d "%~dp0"

set "ROOT=%CD%"
set "DIST=%ROOT%\dist"
set "CONFIG=Release"
set "ARCH=%~1"
if "%ARCH%"=="" set "ARCH=all"

where cmake >nul 2>nul
if errorlevel 1 (
  echo CMake was not found in PATH.
  echo Install CMake or run this from the "x64 Native Tools Command Prompt for VS".
  exit /b 1
)

if /i "%ARCH%"=="all" (
  call :build x64 || exit /b 1
  call :build Win32 || exit /b 1
) else if /i "%ARCH%"=="x64" (
  call :build x64 || exit /b 1
) else if /i "%ARCH%"=="x86" (
  call :build Win32 || exit /b 1
) else (
  echo Usage: build-win.cmd [x64^|x86^|all]
  exit /b 1
)

echo.
echo Done:
dir /b "%DIST%\graph-*.exe"
exit /b 0

:build
set "PLATFORM=%~1"
if /i "%PLATFORM%"=="x64" (set "SUFFIX=x64") else (set "SUFFIX=x86")
set "BUILD=%ROOT%\build-win\%PLATFORM%"

echo.
echo === graph %SUFFIX% (%PLATFORM%) ===
cmake -S "%ROOT%" -B "%BUILD%" -A "%PLATFORM%" || exit /b 1
cmake --build "%BUILD%" --config %CONFIG% --parallel || exit /b 1

if not exist "%DIST%" mkdir "%DIST%"
copy /y "%BUILD%\%CONFIG%\graph.exe" "%DIST%\graph-%SUFFIX%.exe" >nul || exit /b 1
exit /b 0
