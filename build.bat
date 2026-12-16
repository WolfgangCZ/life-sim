@echo off
rem Usage: build.bat [msvc^|gcc]   Default: Visual Studio if installed, otherwise GCC.
setlocal
cd /d "%~dp0"

where cmake >nul 2>nul || (echo CMake was not found in PATH. & exit /b 1)

set "TOOL=%~1"
if not "%TOOL%"=="" goto chosen

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSPATH="
if exist "%VSWHERE%" for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%i"
if defined VSPATH (set "TOOL=msvc") else (set "TOOL=gcc")

:chosen
if /i "%TOOL%"=="msvc" goto msvc
if /i "%TOOL%"=="gcc" goto gcc
echo Unknown compiler "%TOOL%". Use msvc or gcc.
exit /b 1

:msvc
echo Building with Visual Studio
cmake -S . -B build\msvc -A x64 || exit /b 1
cmake --build build\msvc --config Release --parallel || exit /b 1
goto done

:gcc
rem Prefer the 64-bit MSYS2 compiler over an older gcc that may be first in PATH
if exist "C:\msys64\ucrt64\bin\gcc.exe" (
  set "PATH=C:\msys64\ucrt64\bin;%PATH%"
) else if exist "C:\msys64\mingw64\bin\gcc.exe" (
  set "PATH=C:\msys64\mingw64\bin;%PATH%"
)
where gcc >nul 2>nul || (echo GCC was not found. Install MSYS2 or w64devkit and add its bin folder to PATH. & exit /b 1)
where mingw32-make >nul 2>nul && (set "MAKE=mingw32-make") || (set "MAKE=make")
echo Building with GCC
cmake -S . -B build\gcc -G "MinGW Makefiles" -DCMAKE_C_COMPILER=gcc -DCMAKE_MAKE_PROGRAM=%MAKE% -DCMAKE_BUILD_TYPE=Release || exit /b 1
cmake --build build\gcc --parallel 8 || exit /b 1

:done
echo.
echo Done: bin\life_sim.exe
